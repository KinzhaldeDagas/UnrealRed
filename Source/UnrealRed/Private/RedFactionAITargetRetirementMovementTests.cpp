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
#include "NavigationData.h"
#include "Navigation/PathFollowingComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAITargetRetirementMovementRuntimeTest,
    "UnrealRed.AI.Alt.TargetRetirementMovementRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAITargetRetirementMovementRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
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
    Fixture.Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("Target retirement owns an initialized runtime world"), Fixture.World)) { return false; }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
    auto* Controller = World->SpawnActor<ARedFactionAIController>(Spawn);
    if (!Body || !Controller) { AddError(TEXT("Target retirement observer spawn failed.")); return false; }
    Body->bPreviewEnemy = true;
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    Body->bLifeInitialized = true;
    Body->CurrentLife = Body->MaximumLife = 100.0f;
    Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
    Body->SetActorLocation(FVector(0, 0, 96));
    Body->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Controller->Possess(Body);
    Controller->DispatchBeginPlay();
    Body->SetActorTickEnabled(false);
    Controller->SetActorTickEnabled(false);
    auto* Following = Controller->GetPathFollowingComponent();
    if (!TestNotNull(TEXT("The possessed observer owns a real path-following component"), Following)) { return false; }
    Following->SetComponentTickEnabled(false);
    Body->GetCharacterMovement()->SetComponentTickEnabled(false);
    TestTrue(TEXT("The route owner is a live enhanced character"), Body->IsAltAICombatMovementAvailable());

    // This fixture exercises real RequestMove/AbortMove/completion dispatch
    // with explicit two-point paths and synthetic ownership bindings. It does
    // not claim Recast reachability, movement arrival or campaign asset loading.
    const auto SubmitRoute = [&](const FVector& Destination)
    {
        const TArray<FVector> Points {Body->GetNavAgentLocation(), Destination};
        FNavPathSharedPtr Path = MakeShared<FNavigationPath, ESPMode::ThreadSafe>(Points);
        FAIMoveRequest Request(Destination);
        Request.SetUsePathfinding(false);
        Request.SetProjectGoalLocation(false);
        Request.SetAllowPartialPath(false);
        Request.SetAcceptanceRadius(20.0f);
        Request.SetReachTestIncludesAgentRadius(false);
        const FAIRequestID Id = Following->RequestMove(Request, Path);
        TestTrue(TEXT("Explicit path submission owns an actual moving request"),
            Path->IsValid() && Id.IsValid() && Controller->GetCurrentMoveRequestID() == Id &&
            Controller->GetMoveStatus() == EPathFollowingStatus::Moving);
        return Id;
    };
    int32 TargetNumber = 0;
    const auto NewTarget = [&]() -> ARedFactionBrowserCharacter*
    {
        auto* Target = World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
        auto* Player = World->SpawnActor<APlayerController>(Spawn);
        if (!Target || !Player) { return nullptr; }
        Target->bLifeInitialized = true;
        Target->CurrentLife = Target->MaximumLife = 100.0f;
        Target->SetActorLocation(FVector(1500, 300.0f * ++TargetNumber, 96));
        Target->SetActorTickEnabled(false);
        Target->GetCharacterMovement()->SetComponentTickEnabled(false);
        Player->Possess(Target);
        Target->SetPlayerState(World->SpawnActor<APlayerState>(Spawn));
        return Target;
    };
    const auto Observe = [&](ARedFactionBrowserCharacter* Target)
    {
        TestTrue(TEXT("A live player possession is admitted before retirement"), Controller->IsEligibleUnrealCombatTarget(Target));
        Body->UpdatePreviewEnemyCombatTarget(Target, Target->GetActorLocation() + FVector(0, 0, 46),
            ARedFactionBrowserCharacter::EPreviewEnemyCombatTargetObservation::Remembered);
        Body->PreviewEnemyCombatTargetThinkSeconds = 1000.0f;
        Body->PreviewEnemyRetargetSeconds = 1000.0f;
        Body->PreviewEnemyInterestRetargetSeconds = 1000.0f;
        Body->PreviewEnemyActionThinkSeconds = 1000.0f;
        Body->PreviewEnemyCombatWeaponThinkSeconds = 1000.0f;
        Body->PreviewEnemyPauseSeconds = 0.0f;
        TestTrue(TEXT("The production character target owner is established"),
            Body->bPreviewEnemyHasCombatTarget && Body->PreviewEnemyCombatTargetPawn.Get() == Target);
    };
    const auto BindInvestigation = [&](ARedFactionBrowserCharacter* Target, const FAIRequestID Id, const FVector& Destination)
    {
        ++Controller->InvestigationStateRevision;
        Controller->InvestigationTarget = Target;
        Controller->InvestigationPawn = Body;
        Controller->InvestigationMoveId = Id;
        Controller->InvestigationObservation = Target->GetActorLocation();
        Controller->InvestigationDestination = Destination;
        Controller->InvestigationAcceptanceRadius = 20.0f;
        Controller->bInvestigationArrived = false;
    };
    const auto BindCover = [&](const FAIRequestID Id, const FVector& Destination)
    {
        Controller->CoverMovePawn = Body;
        Controller->CoverMoveId = Id;
        Controller->CoverMoveDestination = Destination;
        Controller->CoverMoveAcceptanceRadius = 20.0f;
        Controller->bCoverMoveArrived = false;
        Body->bPreviewEnemyAltAITakingCover = true;
        Body->bPreviewEnemyAltAIHasTacticalDestination = true;
        Body->PreviewEnemyAltAITacticalDestination = Destination;
        Body->PreviewEnemyAltAICoverHoldSeconds = 1.35f;
    };
    const auto ResetOwners = [&]()
    {
        Controller->ClearUnrealInvestigation();
        Controller->ClearUnrealCoverMove();
        Controller->StopMovement();
        Body->ClearPreviewEnemyCombatTarget();
    };
    const FVector InvestigationGoal(900, 0, 0);
    const FVector CoverGoal(0, 900, 0);
    const FVector ReplacementGoal(-800, 300, 0);

    auto* InvestigationTarget = NewTarget();
    if (!TestNotNull(TEXT("Investigation target spawned"), InvestigationTarget)) { return false; }
    Observe(InvestigationTarget);
    const FAIRequestID Investigation = SubmitRoute(InvestigationGoal);
    BindInvestigation(InvestigationTarget, Investigation, InvestigationGoal);
    int32 InvestigationAbortCount = 0;
    bool bInvestigationOwnerRetiredBeforeCallback = false;
    const FDelegateHandle InvestigationCallback = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Id, const FPathFollowingResult& Result)
        {
            if (Id != Investigation) { return; }
            InvestigationAbortCount += Result.Code == EPathFollowingResult::Aborted ? 1 : 0;
            bInvestigationOwnerRetiredBeforeCallback = !Controller->InvestigationMoveId.IsValid() &&
                !Controller->InvestigationTarget.IsValid() && !Body->bPreviewEnemyHasCombatTarget;
        });
    InvestigationTarget->ReleaseRuntimeMemory();
    Body->ClearPreviewEnemyCombatTarget();
    Following->OnRequestFinished.Remove(InvestigationCallback);
    TestEqual(TEXT("Terminal target cleanup aborts its actual investigation once"), InvestigationAbortCount, 1);
    TestTrue(TEXT("Character and investigation ownership retire before completion dispatch"), bInvestigationOwnerRetiredBeforeCallback);
    TestFalse(TEXT("Retired investigation leaves no current path"), Controller->GetCurrentMoveRequestID().IsValid());

    ResetOwners();
    auto* CoverTarget = NewTarget();
    if (!TestNotNull(TEXT("Cover target spawned"), CoverTarget)) { return false; }
    Observe(CoverTarget);
    const FAIRequestID Cover = SubmitRoute(CoverGoal);
    BindCover(Cover, CoverGoal);
    CoverTarget->ReleaseRuntimeMemory();
    Body->ClearPreviewEnemyCombatTarget();
    FVector OwnedCover;
    bool bArrived = false;
    TestFalse(TEXT("Terminal target cleanup retires actual cover movement"), Controller->GetCurrentMoveRequestID().IsValid());
    TestFalse(TEXT("The old controller cover owner is gone"), Controller->GetUnrealCoverMoveState(OwnedCover, bArrived));
    TestFalse(TEXT("The old character cover flags are gone"), Body->bPreviewEnemyAltAITakingCover);

    ResetOwners();
    auto* ForeignTarget = NewTarget();
    if (!TestNotNull(TEXT("Foreign-route target spawned"), ForeignTarget)) { return false; }
    Observe(ForeignTarget);
    const FAIRequestID SupersededInvestigation = SubmitRoute(InvestigationGoal);
    BindInvestigation(ForeignTarget, SupersededInvestigation, InvestigationGoal);
    const FAIRequestID Foreign = SubmitRoute(ReplacementGoal);
    TestFalse(TEXT("Real supersession already retired the old investigation request ID"), Controller->InvestigationMoveId.IsValid());
    ForeignTarget->ReleaseRuntimeMemory();
    Body->UpdatePreviewEnemyMovement(0.01f);
    TestTrue(TEXT("Terminal target cleanup and outer combat fallback preserve a foreign request"),
        Controller->GetCurrentMoveRequestID() == Foreign && Controller->GetMoveStatus() == EPathFollowingStatus::Moving);
    TestFalse(TEXT("Foreign movement does not preserve the retired combat target"), Body->bPreviewEnemyHasCombatTarget);
    TestFalse(TEXT("Foreign movement does not preserve the old investigation target binding"), Controller->InvestigationTarget.IsValid());

    ResetOwners();
    auto* FreshTarget = NewTarget();
    if (!TestNotNull(TEXT("Callback replacement target spawned"), FreshTarget)) { return false; }
    for (const float QueryDelay : {1000.0f, 0.0f})
    {
        ResetOwners();
        auto* OldTarget = NewTarget();
        if (!TestNotNull(TEXT("Callback old target spawned"), OldTarget)) { return false; }
        Observe(OldTarget);
        const FAIRequestID OldRequest = SubmitRoute(InvestigationGoal);
        BindInvestigation(OldTarget, OldRequest, InvestigationGoal);
        FAIRequestID NewCover = FAIRequestID::InvalidRequest;
        int32 ReplacementCallbacks = 0;
        bool bCharacterClearedBeforeReplacement = false;
        const FDelegateHandle ReplacementCallback = Following->OnRequestFinished.AddLambda(
            [&](FAIRequestID Id, const FPathFollowingResult& Result)
            {
                if (Id != OldRequest || Result.Code != EPathFollowingResult::Aborted) { return; }
                ++ReplacementCallbacks;
                bCharacterClearedBeforeReplacement = !Body->bPreviewEnemyHasCombatTarget &&
                    !Body->PreviewEnemyCombatTargetPawn.IsValid();
                Observe(FreshTarget);
                // Exercise the real revision-changing cleanup before binding
                // an explicit replacement path; no navmesh is implied.
                Controller->ClearUnrealCoverMove();
                NewCover = SubmitRoute(CoverGoal);
                BindCover(NewCover, CoverGoal);
            });
        OldTarget->ReleaseRuntimeMemory();
        // Test both the cached-target shortcut and an expired selection query:
        // neither may abort a route before the Character publishes retirement.
        Body->PreviewEnemyCombatTargetThinkSeconds = QueryDelay;
        Body->UpdatePreviewEnemyMovement(0.01f);
        Following->OnRequestFinished.Remove(ReplacementCallback);
        const FString Context = FString::Printf(TEXT(" (query timer %.0f)"), QueryDelay);
        TestEqual(TEXT("Old investigation completion dispatches one replacement decision") + Context, ReplacementCallbacks, 1);
        TestTrue(TEXT("Replacement observes already cleared character ownership") + Context, bCharacterClearedBeforeReplacement);
        TestTrue(TEXT("The actual combat movement caller preserves its callback's fresh target") + Context,
            Body->bPreviewEnemyHasCombatTarget && Body->PreviewEnemyCombatTargetPawn.Get() == FreshTarget);
        TestTrue(TEXT("The callback's newer cover request survives old cleanup and idle fallback") + Context,
            NewCover.IsValid() && Controller->GetCurrentMoveRequestID() == NewCover &&
            Controller->CoverMoveId == NewCover && Controller->GetUnrealCoverMoveState(OwnedCover, bArrived) && !bArrived);
        TestTrue(TEXT("The callback's new character cover state survives") + Context,
            Body->bPreviewEnemyAltAITakingCover && Body->PreviewEnemyAltAITacticalDestination.Equals(CoverGoal));
    }

    ResetOwners();
    auto* UnrelatedOldTarget = NewTarget();
    if (!TestNotNull(TEXT("Unrelated retired target spawned"), UnrelatedOldTarget)) { return false; }
    Observe(UnrelatedOldTarget);
    const FAIRequestID Unrelated = SubmitRoute(ReplacementGoal);
    BindInvestigation(FreshTarget, Unrelated, ReplacementGoal);
    UnrelatedOldTarget->ReleaseRuntimeMemory();
    Body->ClearPreviewEnemyCombatTarget();
    TestTrue(TEXT("Retiring a different target cannot cancel the current investigation owner"),
        Controller->GetCurrentMoveRequestID() == Unrelated && Controller->InvestigationMoveId == Unrelated &&
        Controller->InvestigationTarget.Get() == FreshTarget);

    ResetOwners();
    auto* OriginalTarget = NewTarget();
    if (!TestNotNull(TEXT("Original control target spawned"), OriginalTarget)) { return false; }
    Observe(OriginalTarget);
    const FAIRequestID OriginalForeign = SubmitRoute(InvestigationGoal);
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    OriginalTarget->ReleaseRuntimeMemory();
    Body->ClearPreviewEnemyCombatTarget();
    TestTrue(TEXT("Original target clearing retains its established foreign-movement behavior"),
        Controller->GetCurrentMoveRequestID() == OriginalForeign);
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    ResetOwners();
    return !HasAnyErrors();
}
#endif
