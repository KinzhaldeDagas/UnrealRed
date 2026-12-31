#include "RedFactionBrowserCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionAIController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionCharacterPauseOwnershipTest,
    "UnrealRed.Character.Pause.TickOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionCharacterPauseOwnershipTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    struct FWorldScope
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ~FWorldScope()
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
    if (!TestNotNull(TEXT("Pause tests own an actual game world"), Fixture.World)) { return false; }
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    // These component/lifecycle transactions need no visual asset bootstrap.
    const auto SpawnCharacter = [&]()
    {
        ARedFactionBrowserCharacter* Character = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        if (Character)
        {
            Character->bLifeInitialized = true;
            Character->CurrentLife = Character->MaximumLife = 100;
            Character->AIPipeline = ERedFactionAIPipeline::Unreal;
            Character->SetActorTickEnabled(true);
            Character->GetCharacterMovement()->SetComponentTickEnabled(true);
        }
        return Character;
    };
    ARedFactionBrowserCharacter* Character = SpawnCharacter();
    ARedFactionAIController* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!Character || !Controller) { return false; }
    Controller->Possess(Character);
    Controller->SetActorTickEnabled(true);
    UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
    for (const EMovementMode Mode : {MOVE_Walking, MOVE_Falling, MOVE_Flying, MOVE_Custom, MOVE_None})
    {
        Movement->SetMovementMode(Mode, Mode == MOVE_Custom ? 7 : 0);
        Movement->SetComponentTickEnabled(true);
        Movement->Velocity = FVector(120, 40, -90);
        Character->SetPreviewWorldPaused(true);
        TestFalse(TEXT("Pause disables character actor ticking"), Character->IsActorTickEnabled());
        TestFalse(TEXT("Pause disables movement component ticking"), Movement->IsComponentTickEnabled());
        TestFalse(TEXT("Pause disables the owned AI controller tick"), Controller->IsActorTickEnabled());
        TestTrue(TEXT("The existing immediate-stop velocity contract is retained"), Movement->Velocity.IsNearlyZero());
        Character->SetPreviewWorldPaused(true);
        Character->SetPreviewWorldPaused(false);
        TestEqual(TEXT("Resume preserves the current movement mode"), Movement->MovementMode.GetValue(), Mode);
        TestEqual(TEXT("Resume preserves the current custom movement mode"), Movement->CustomMovementMode, static_cast<uint8>(Mode == MOVE_Custom ? 7 : 0));
        TestTrue(TEXT("Repeated pause retains the original actor tick state"), Character->IsActorTickEnabled());
        TestTrue(TEXT("Repeated pause retains the original movement tick state"), Movement->IsComponentTickEnabled());
        TestTrue(TEXT("Repeated pause retains the original controller tick state"), Controller->IsActorTickEnabled());
        TestTrue(TEXT("Resume does not manufacture pre-pause route velocity"), Movement->Velocity.IsNearlyZero());
    }
    Character->SetActorTickEnabled(false);
    Movement->SetComponentTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    Character->SetPreviewWorldPaused(true);
    Character->SetPreviewWorldPaused(false);
    TestFalse(TEXT("An already-disabled actor remains disabled"), Character->IsActorTickEnabled());
    TestFalse(TEXT("An already-disabled movement component remains disabled"), Movement->IsComponentTickEnabled());
    TestFalse(TEXT("An already-disabled controller remains disabled"), Controller->IsActorTickEnabled());

    Character->SetActorTickEnabled(true);
    Movement->SetComponentTickEnabled(true);
    Movement->SetMovementMode(MOVE_Falling);
    Controller->SetActorTickEnabled(true);
    Character->SetPreviewWorldPaused(true);
    Movement->DisableMovement();
    Character->SetPreviewWorldPaused(false);
    TestEqual(TEXT("A lifecycle movement disable during pause survives resume"), Movement->MovementMode.GetValue(), MOVE_None);
    TestFalse(TEXT("Resume does not enable the newly disabled movement component"), Movement->IsComponentTickEnabled());

    // Controller ownership can change while the first pawn stays paused.
    Movement->SetMovementMode(MOVE_Walking);
    Movement->SetComponentTickEnabled(true);
    ARedFactionBrowserCharacter* OtherCharacter = SpawnCharacter();
    ARedFactionAIController* Replacement = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!OtherCharacter || !Replacement) { return false; }
    Controller->SetActorTickEnabled(true);
    Character->SetPreviewWorldPaused(true);
    Controller->Possess(OtherCharacter);
    TestTrue(TEXT("Unpossession releases the old controller tick before reuse"), Controller->IsActorTickEnabled());
    Replacement->Possess(Character);
    Replacement->SetActorTickEnabled(false);
    Character->SetPreviewWorldPaused(false);
    TestFalse(TEXT("Resuming the first pawn never enables its replacement controller"), Replacement->IsActorTickEnabled());
    TestTrue(TEXT("Resuming the first pawn does not disable the reused old controller"), Controller->IsActorTickEnabled());
    Character->SetPreviewWorldPaused(true);
    Replacement->Possess(OtherCharacter);
    TestFalse(TEXT("A previously disabled controller stays disabled when reused"), Replacement->IsActorTickEnabled());
    Character->SetPreviewWorldPaused(false);

    // A dead pawn must resume retirement/presentation, without locomotion.
    Controller->Possess(Character);
    Controller->SetActorTickEnabled(true);
    Character->bCombatDead = true;
    Character->CurrentLife = 0;
    Movement->DisableMovement();
    Movement->SetComponentTickEnabled(false);
    Character->SetActorTickEnabled(true);
    Character->SetPreviewWorldPaused(true);
    Character->SetPreviewWorldPaused(false);
    TestEqual(TEXT("An already-dead body stays in MOVE_None"), Movement->MovementMode.GetValue(), MOVE_None);
    TestFalse(TEXT("An already-dead body does not regain movement ticking"), Movement->IsComponentTickEnabled());
    TestFalse(TEXT("An already-dead body does not regain AI controller ticking"), Controller->IsActorTickEnabled());
    TestTrue(TEXT("Death finalization retains its actor tick after resume"), Character->IsActorTickEnabled());
    Character->bCombatDead = false;
    Character->CurrentLife = 100;
    Character->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    TestTrue(TEXT("Same-pawn live respawn releases its retained controller pause lease"), Controller->IsActorTickEnabled());
    Character->SetPreviewWorldPaused(true);
    Character->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    TestFalse(TEXT("Live configuration reasserts pause at its own boundary"), Movement->IsComponentTickEnabled());
    Movement->SetComponentTickEnabled(true);
    Character->SetPreviewWorldPaused(true);
    TestFalse(TEXT("Repeated pause reasserts suppression after respawn setup"), Movement->IsComponentTickEnabled());
    Character->bCombatDead = true;
    Character->CurrentLife = 0;
    Movement->DisableMovement();
    Character->SetPreviewWorldPaused(false);
    TestFalse(TEXT("Death during pause cannot regain movement ticking"), Movement->IsComponentTickEnabled());
    TestFalse(TEXT("Death during pause cannot regain AI controller ticking"), Controller->IsActorTickEnabled());
    TestTrue(TEXT("Death during pause still resumes retirement ticking"), Character->IsActorTickEnabled());
    Character->SetPreviewWorldPaused(true);
    Character->bCombatDead = false;
    Character->CurrentLife = 100;
    Character->ConfigureAsPreviewEnemy(ERedFactionAIPipeline::Unreal);
    TestFalse(TEXT("A new life configured during pause remains suppressed"), Movement->IsComponentTickEnabled());
    Character->SetPreviewWorldPaused(false);
    TestTrue(TEXT("The new life's movement snapshot replaces the prior dead snapshot"), Movement->IsComponentTickEnabled());
    TestTrue(TEXT("The new live configuration releases its controller pause lease"), Controller->IsActorTickEnabled());
    Character->bMultiplayerCorpsePresentation = true;
    Character->SetPreviewWorldPaused(true);
    Character->SetPreviewWorldPaused(false);
    TestFalse(TEXT("A retained corpse cannot regain locomotion"), Movement->IsComponentTickEnabled());
    TestTrue(TEXT("A retained corpse keeps its retirement actor tick"), Character->IsActorTickEnabled());

    ARedFactionBrowserCharacter* Released = SpawnCharacter();
    ARedFactionBrowserCharacter* Removed = SpawnCharacter();
    if (!Released || !Removed) { return false; }
    Released->SetPreviewWorldPaused(true);
    Released->ReleaseRuntimeMemory();
    Released->SetPreviewWorldPaused(false);
    TestFalse(TEXT("Runtime release retires the actor tick snapshot"), Released->IsActorTickEnabled());
    TestFalse(TEXT("Runtime release retires the movement tick snapshot"), Released->GetCharacterMovement()->IsComponentTickEnabled());
    Removed->bCharacterVisualLoaded = true; // no decoded visual needed for tick ownership
    Removed->DispatchBeginPlay();
    TestTrue(TEXT("The reentry fixture actually dispatched BeginPlay"), Removed->HasActorBegunPlay());
    Removed->SetPreviewWorldPaused(true);
    Removed->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
    TestFalse(TEXT("Real RouteEndPlay retires pause ownership"), Removed->bPreviewPauseTickSnapshotValid);
    TestFalse(TEXT("Stream-out retires the old lifecycle's actor tick snapshot"), Removed->IsActorTickEnabled());
    TestFalse(TEXT("Stream-out retires the old lifecycle's movement tick snapshot"), Removed->GetCharacterMovement()->IsComponentTickEnabled());
    Removed->UnregisterAllComponents();
    Removed->RegisterAllComponents();
    Removed->PreInitializeComponents();
    Removed->InitializeComponents();
    Removed->PostInitializeComponents();
    // The new lifecycle selects a different current mode/tick setup before
    // BeginPlay. A retired snapshot may neither replace it nor unpause it.
    Removed->SetActorTickEnabled(true);
    Removed->GetCharacterMovement()->SetComponentTickEnabled(true);
    Removed->GetCharacterMovement()->SetMovementMode(MOVE_Flying);
    Removed->DispatchBeginPlay(true);
    TestTrue(TEXT("The retained actor enters a real second BeginPlay"), Removed->HasActorBegunPlay());
    TestFalse(TEXT("Final BeginPlay keeps a paused reentry's actor tick disabled"), Removed->IsActorTickEnabled());
    TestFalse(TEXT("Final BeginPlay keeps a paused reentry's movement tick disabled"), Removed->GetCharacterMovement()->IsComponentTickEnabled());
    Removed->SetPreviewWorldPaused(false);
    TestTrue(TEXT("Resume restores the new lifecycle's actor tick"), Removed->IsActorTickEnabled());
    TestTrue(TEXT("Resume restores the new lifecycle's movement tick"), Removed->GetCharacterMovement()->IsComponentTickEnabled());
    TestEqual(TEXT("Resume preserves the reentry lifecycle's current mode"), Removed->GetCharacterMovement()->MovementMode.GetValue(), MOVE_Flying);

    OtherCharacter->AIPipeline = ERedFactionAIPipeline::Original;
    OtherCharacter->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    OtherCharacter->SetPreviewWorldPaused(true);
    OtherCharacter->SetPreviewWorldPaused(false);
    TestEqual(TEXT("Original walking behavior is unchanged by pause restoration"),
        OtherCharacter->GetCharacterMovement()->MovementMode.GetValue(), MOVE_Walking);

    auto* Hidden = SpawnCharacter();
    if (!Hidden) return false;
    Hidden->GetCharacterMovement()->Velocity = FVector(100, 20, 0);
    Hidden->SetMissionInactive(true);
    TestTrue(TEXT("Common inactivity hides the actor"), Hidden->IsHidden());
    TestFalse(TEXT("Common inactivity removes actor collision"), Hidden->GetActorEnableCollision());
    TestFalse(TEXT("Inactive body cannot be selected by Alt AI"), Hidden->IsAltAICombatTargetAvailable());
    TestFalse(TEXT("Inactive body is not an entity door occupant"), Hidden->IsMoverEntityOccupant());
    TestTrue(TEXT("Inactivity retains velocity rather than assigning preview pause's stop"),
        Hidden->GetCharacterMovement()->Velocity.Equals(FVector(100, 20, 0)));
    FString FireError;
    TestFalse(TEXT("Inactive body rejects fire before weapon lookup or ammo mutation"),
        Hidden->ConsumeEquippedWeaponFireCost(false, nullptr, FireError, false));
    TestEqual(TEXT("Inactive firing reports its admission reason"), FireError, FString(TEXT("Inactive common object cannot fire.")));
    Hidden->SetActorHiddenInGame(false);
    Hidden->SetCharacterCollisionEnabled(true);
    Hidden->SetPreviewWorldPaused(false);
    TestTrue(TEXT("Visual refresh cannot reveal a common-inactive body"), Hidden->IsHidden());
    TestFalse(TEXT("Collision refresh cannot reactivate a common-inactive body"), Hidden->GetActorEnableCollision());
    TestFalse(TEXT("World resume cannot resume an inactive actor"), Hidden->IsActorTickEnabled());
    auto* HiddenController = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!HiddenController) return false;
    HiddenController->SetActorTickEnabled(true);
    TestTrue(TEXT("New controller fixture starts with an enabled tick"), HiddenController->IsActorTickEnabled());
    HiddenController->Possess(Hidden);
    TestFalse(TEXT("Controller acquired after hide inherits suppression"), HiddenController->IsActorTickEnabled());
    Hidden->SetPreviewWorldPaused(true);
    Hidden->SetMissionInactive(false);
    TestFalse(TEXT("UnHide restores current presentation"), Hidden->IsHidden());
    TestTrue(TEXT("UnHide restores current collision intent"), Hidden->GetActorEnableCollision());
    TestFalse(TEXT("UnHide cannot resume an explicitly paused actor"), Hidden->IsActorTickEnabled());
    TestFalse(TEXT("UnHide cannot resume an explicitly paused controller"), HiddenController->IsActorTickEnabled());
    Hidden->SetPreviewWorldPaused(false);
    TestTrue(TEXT("Clearing both owners restores actor ticking"), Hidden->IsActorTickEnabled());
    TestTrue(TEXT("Clearing both owners restores controller ticking"), HiddenController->IsActorTickEnabled());
    Hidden->IdleVariantCooldownSeconds = 1;
    Hidden->SetMissionInactive(false);
    TestTrue(TEXT("Repeated reactivation refreshes RF idle deadline"),
        Hidden->IdleVariantCooldownSeconds >= 30 && Hidden->IdleVariantCooldownSeconds <= 60);
    Hidden->bCombatDead = true;
    Hidden->RefreshDeathCollision();
    TestTrue(TEXT("A falling body can still be hit"), Hidden->GetActorEnableCollision());
    Hidden->bDeathPresentationFinalized = true;
    Hidden->RefreshDeathCollision();
    TestFalse(TEXT("A body that lies leaves no standing capsule"), Hidden->GetActorEnableCollision());
    Hidden->bCombatDead = Hidden->bDeathPresentationFinalized = false;
    Hidden->SetActorHiddenInGame(false);
    TestTrue(TEXT("The next life collides again"), Hidden->GetActorEnableCollision());
    Hidden->SetMissionInactive(true);
    Hidden->bCombatDead = true; Hidden->CurrentLife = 0;
    Hidden->GetCharacterMovement()->DisableMovement();
    Hidden->SetCharacterCollisionEnabled(false);
    Hidden->SetActorHiddenInGame(true);
    Hidden->SetMissionInactive(false);
    TestTrue(TEXT("A later death hide survives mission reactivation"), Hidden->IsHidden());
    TestFalse(TEXT("A later death collision disable survives reactivation"), Hidden->GetActorEnableCollision());
    TestFalse(TEXT("Reactivation cannot restart dead locomotion"), Hidden->GetCharacterMovement()->IsComponentTickEnabled());
    TestFalse(TEXT("Reactivation cannot restart dead AI"), HiddenController->IsActorTickEnabled());
    Hidden->bMultiplayerCorpsePresentation = true;
    Hidden->SetMissionInactive(true);
    TestTrue(TEXT("Inactive logical corpse retains RF endpoint occupancy candidacy"), Hidden->IsMoverCorpseOccupant());
    return !HasAnyErrors();
}
#endif
