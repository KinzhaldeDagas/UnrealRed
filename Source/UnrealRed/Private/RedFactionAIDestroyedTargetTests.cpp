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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAltAIDestroyedTargetRuntimeTest,
    "UnrealRed.AI.Alt.DestroyedTargetRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAltAIDestroyedTargetRuntimeTest::RunTest(const FString& Parameters)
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
    if (!TestNotNull(TEXT("Destroyed-target retirement owns an initialized runtime world"), Fixture.World)) { return false; }
    UWorld* World = Fixture.World;
    World->CreateAISystem();
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Body = World->SpawnActor<ARedFactionBrowserCharacter>(Spawn);
    auto* Controller = World->SpawnActor<ARedFactionAIController>(Spawn);
    if (!Body || !Controller) { AddError(TEXT("Destroyed-target retirement observer spawn failed.")); return false; }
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
        APlayerState* State = World->SpawnActor<APlayerState>(Spawn);
        if (!State) { return nullptr; }
        Target->SetPlayerState(State);
        Player->SetActorTickEnabled(false);
        return Target;
    };
    const auto DestroyTarget = [&](ARedFactionBrowserCharacter*& Target) -> TWeakObjectPtr<const APawn>
    {
        // Capture the object index/serial before Destroy invalidates Get().
        // Never dereference the raw pointer after successful destruction.
        const TWeakObjectPtr<const APawn> Identity(Target);
        TestTrue(TEXT("Actual target destruction succeeds"), Target && Target->Destroy());
        Target = nullptr;
        TestNull(TEXT("The destroyed target no longer resolves through its weak pointer"), Identity.Get());
        TestFalse(TEXT("A destroyed identity remains distinct from an explicitly reset pointer"), Identity.IsExplicitlyNull());
        return Identity;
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
                Controller->InvestigationTarget.IsExplicitlyNull() && !Body->bPreviewEnemyHasCombatTarget &&
                Body->PreviewEnemyCombatTargetPawn.IsExplicitlyNull();
        });
    const TWeakObjectPtr<const APawn> InvestigationIdentity = DestroyTarget(InvestigationTarget);
    TestTrue(TEXT("The investigation retains the exact destroyed target identity before cleanup"),
        Controller->InvestigationTarget.HasSameIndexAndSerialNumber(InvestigationIdentity));
    Body->ClearPreviewEnemyCombatTarget();
    Body->ClearPreviewEnemyCombatTarget();
    Following->OnRequestFinished.Remove(InvestigationCallback);
    TestEqual(TEXT("Destroyed target cleanup aborts its actual investigation exactly once across repeated clears"), InvestigationAbortCount, 1);
    TestTrue(TEXT("Character and investigation ownership retire before completion dispatch"), bInvestigationOwnerRetiredBeforeCallback);
    TestFalse(TEXT("Retired investigation leaves no current path"), Controller->GetCurrentMoveRequestID().IsValid());

    ResetOwners();
    auto* CoverTarget = NewTarget();
    if (!TestNotNull(TEXT("Cover target spawned"), CoverTarget)) { return false; }
    Observe(CoverTarget);
    const FAIRequestID Cover = SubmitRoute(CoverGoal);
    BindCover(Cover, CoverGoal);
    int32 CoverAbortCount = 0;
    bool bCoverRetiredBeforeCallback = false;
    const FDelegateHandle CoverCallback = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Id, const FPathFollowingResult& Result)
        {
            if (Id != Cover || Result.Code != EPathFollowingResult::Aborted) { return; }
            ++CoverAbortCount;
            bCoverRetiredBeforeCallback = !Controller->CoverMoveId.IsValid() &&
                !Body->bPreviewEnemyHasCombatTarget && Body->PreviewEnemyCombatTargetPawn.IsExplicitlyNull() &&
                !Body->bPreviewEnemyAltAITakingCover && !Body->bPreviewEnemyAltAIHasTacticalDestination;
        });
    DestroyTarget(CoverTarget);
    Body->ClearPreviewEnemyCombatTarget();
    Following->OnRequestFinished.Remove(CoverCallback);
    TestEqual(TEXT("Destroyed target cleanup aborts its actual cover request once"), CoverAbortCount, 1);
    TestTrue(TEXT("Character and controller cover ownership retire before the abort callback"), bCoverRetiredBeforeCallback);
    FVector OwnedCover;
    bool bArrived = false;
    TestFalse(TEXT("Destroyed target cleanup retires actual cover movement"), Controller->GetCurrentMoveRequestID().IsValid());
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
    DestroyTarget(ForeignTarget);
    Body->UpdatePreviewEnemyMovement(0.01f);
    TestTrue(TEXT("Destroyed target cleanup and outer combat fallback preserve a foreign request"),
        Controller->GetCurrentMoveRequestID() == Foreign && Controller->GetMoveStatus() == EPathFollowingStatus::Moving);
    TestFalse(TEXT("Foreign movement does not preserve the retired combat target"), Body->bPreviewEnemyHasCombatTarget);
    TestTrue(TEXT("Foreign movement does not preserve the old investigation target binding"), Controller->InvestigationTarget.IsExplicitlyNull());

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
                    Body->PreviewEnemyCombatTargetPawn.IsExplicitlyNull() &&
                    Controller->InvestigationTarget.IsExplicitlyNull() && !Controller->InvestigationMoveId.IsValid();
                Observe(FreshTarget);
                // Exercise the real revision-changing cleanup before binding
                // an explicit replacement path; no navmesh is implied.
                Controller->ClearUnrealCoverMove();
                NewCover = SubmitRoute(CoverGoal);
                BindCover(NewCover, CoverGoal);
            });
        DestroyTarget(OldTarget);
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
    auto* SelectedTarget = NewTarget();
    auto* DifferentInvestigationTarget = NewTarget();
    if (!TestNotNull(TEXT("Selected identity A spawned"), SelectedTarget) ||
        !TestNotNull(TEXT("Distinct investigation identity B spawned"), DifferentInvestigationTarget)) { return false; }
    Observe(SelectedTarget);
    const FAIRequestID DifferentInvestigation = SubmitRoute(ReplacementGoal);
    BindInvestigation(DifferentInvestigationTarget, DifferentInvestigation, ReplacementGoal);
    const TWeakObjectPtr<const APawn> SelectedIdentity = DestroyTarget(SelectedTarget);
    const TWeakObjectPtr<const APawn> DifferentIdentity = DestroyTarget(DifferentInvestigationTarget);
    TestFalse(TEXT("Two independently destroyed targets preserve distinct object index/serial identities"),
        SelectedIdentity.HasSameIndexAndSerialNumber(DifferentIdentity));
    TestTrue(TEXT("Both destroyed identities resolve null without becoming explicitly null"),
        SelectedIdentity.Get() == nullptr && DifferentIdentity.Get() == nullptr &&
        !SelectedIdentity.IsExplicitlyNull() && !DifferentIdentity.IsExplicitlyNull());
    int32 DifferentAbortCount = 0;
    const FDelegateHandle DifferentCallback = Following->OnRequestFinished.AddLambda(
        [&](FAIRequestID Id, const FPathFollowingResult& Result)
        {
            if (Id == DifferentInvestigation && Result.Code == EPathFollowingResult::Aborted) { ++DifferentAbortCount; }
        });
    Body->ClearPreviewEnemyCombatTarget();
    TestTrue(TEXT("Retiring destroyed selected A cannot mistake destroyed investigation B for the same null actor"),
        Controller->GetCurrentMoveRequestID() == DifferentInvestigation &&
        Controller->InvestigationMoveId == DifferentInvestigation &&
        Controller->InvestigationTarget.HasSameIndexAndSerialNumber(DifferentIdentity));
    TestTrue(TEXT("The selected destroyed identity is explicitly reset after character cleanup"),
        !Body->bPreviewEnemyHasCombatTarget && Body->PreviewEnemyCombatTargetPawn.IsExplicitlyNull());
    Body->ClearPreviewEnemyCombatTarget();
    Controller->RetireUnrealCombatTargetMoves(TWeakObjectPtr<const APawn>());
    TestTrue(TEXT("An explicitly reset selection and empty identity cannot retire arbitrary investigation ownership"),
        Controller->GetCurrentMoveRequestID() == DifferentInvestigation &&
        Controller->InvestigationMoveId == DifferentInvestigation &&
        Controller->InvestigationTarget.HasSameIndexAndSerialNumber(DifferentIdentity));
    TestEqual(TEXT("Neither a different stale identity nor an empty identity aborts the unrelated request"), DifferentAbortCount, 0);
    Following->OnRequestFinished.Remove(DifferentCallback);

    ResetOwners();
    const FAIRequestID UnselectedCover = SubmitRoute(CoverGoal);
    BindCover(UnselectedCover, CoverGoal);
    Body->ClearPreviewEnemyCombatTarget();
    Controller->RetireUnrealCombatTargetMoves(TWeakObjectPtr<const APawn>());
    TestTrue(TEXT("A null/reset selection cannot retire an arbitrary controller cover request"),
        Controller->GetCurrentMoveRequestID() == UnselectedCover &&
        Controller->CoverMoveId == UnselectedCover &&
        Controller->GetUnrealCoverMoveState(OwnedCover, bArrived));

    ResetOwners();
    auto* OriginalTarget = NewTarget();
    if (!TestNotNull(TEXT("Original control target spawned"), OriginalTarget)) { return false; }
    Observe(OriginalTarget);
    const FAIRequestID OriginalForeign = SubmitRoute(InvestigationGoal);
    BindInvestigation(OriginalTarget, OriginalForeign, InvestigationGoal);
    Body->AIPipeline = ERedFactionAIPipeline::Original;
    const TWeakObjectPtr<const APawn> OriginalIdentity = DestroyTarget(OriginalTarget);
    Body->ClearPreviewEnemyCombatTarget();
    TestTrue(TEXT("Original target clearing retains its established foreign-movement behavior"),
        Controller->GetCurrentMoveRequestID() == OriginalForeign &&
        Controller->InvestigationMoveId == OriginalForeign &&
        Controller->InvestigationTarget.HasSameIndexAndSerialNumber(OriginalIdentity));
    Body->AIPipeline = ERedFactionAIPipeline::Unreal;
    ResetOwners();
    AddInfo(TEXT("Destroyed-target lifecycle uses real Destroy, weak object identities, RequestMove/AbortMove and synchronous callbacks; explicit paths and synthetic owner bindings do not establish Recast reachability or physical arrival."));
    return !HasAnyErrors();
}
#endif

