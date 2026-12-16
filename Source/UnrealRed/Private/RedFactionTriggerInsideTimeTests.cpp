#include "RedFactionTriggerInsideTime.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RedFactionImportedLevelActor.h"
#include "RedFactionImportLibrary.h"
#include "RedFactionInstallSubsystem.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

namespace
{
struct FTriggerTimeWorld
{
    UGameInstance* Instance = nullptr;
    UWorld* World = nullptr;
    bool Initialize()
    {
        Instance = NewObject<UGameInstance>(GEngine);
        Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        World = Instance->GetWorld();
        return World != nullptr;
    }
    ~FTriggerTimeWorld()
    {
        if (World) World->EndPlay(EEndPlayReason::Quit);
        if (Instance) Instance->Shutdown();
        if (World && GEngine)
        {
            GEngine->ShutdownWorldNetDriver(World); World->DestroyWorld(true);
            World->SetPhysicsScene(nullptr); GEngine->DestroyWorldContext(World);
        }
    }
};
using EQuery = ERedFactionTriggerQueryResult;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerInsideTimeTest,
    "UnrealRed.Mission.TriggerInsideTime.State", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerInsideTimeTest::RunTest(const FString& Parameters)
{
    FRedFactionTriggerInsideTime Timer;
    TestEqual(TEXT("First valid query arms and waits"), Timer.Query(true, 1.2504f, 100), EQuery::Waiting);
    TestEqual(TEXT("InsideTime rounds to source milliseconds"), Timer.GetDeadlineMilliseconds(), int64(1350));
    TestEqual(TEXT("Another actor's valid query keeps the original deadline"), Timer.Query(true, 1.2504f, 900), EQuery::Waiting);
    TestEqual(TEXT("Deadline was not restarted"), Timer.GetDeadlineMilliseconds(), int64(1350));
    TestEqual(TEXT("Exact deadline admits the current caller"), Timer.Query(true, 1.2504f, 1350), EQuery::Ready);
    TestEqual(TEXT("Timer resets before activation attempt"), Timer.GetDeadlineMilliseconds(), int64(-1));
    Timer.Query(true, 2, 1400);
    TestEqual(TEXT("Any failed common query resets the shared timer"), Timer.Query(false, 2, 1500), EQuery::Rejected);
    TestEqual(TEXT("Failure disarms"), Timer.GetDeadlineMilliseconds(), int64(-1));
    TestEqual(TEXT("A new actor starts a fresh interval after failure"), Timer.Query(true, 2, 1600), EQuery::Waiting);
    TestEqual(TEXT("Fresh interval uses current clock"), Timer.GetDeadlineMilliseconds(), int64(3600));
    Timer.Reset();
    TestEqual(TEXT("Positive submillisecond duration still waits on first query"), Timer.Query(true, .0001f, 2000), EQuery::Waiting);
    TestEqual(TEXT("Rounded zero duration completes on the next query"), Timer.Query(true, .0001f, 2000), EQuery::Ready);
    TestEqual(TEXT("Authored zero bypasses InsideTime immediately"), Timer.Query(true, 0, 2000), EQuery::Ready);
    constexpr int64 Period = FRedFactionTriggerInsideTime::ClockPeriodMilliseconds;
    Timer.Query(true, .5f, Period - 250);
    TestEqual(TEXT("Arming wraps the source game clock"), Timer.GetDeadlineMilliseconds(), int64(250));
    TestEqual(TEXT("Wrapped deadline is pending before rollover"), Timer.Query(true, .5f, Period - 100), EQuery::Waiting);
    TestEqual(TEXT("Wrapped deadline completes after rollover"), Timer.Query(true, .5f, 250), EQuery::Ready);
    Timer.Query(true, .5f, Period - 500);
    TestEqual(TEXT("Exact-period deadline preserves the native boundary"), Timer.GetDeadlineMilliseconds(), Period);
    TestEqual(TEXT("Exact-period deadline is elapsed at clock zero"), Timer.Query(true, .5f, 0), EQuery::Ready);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerInsideTimeWorldTest,
    "UnrealRed.Mission.TriggerInsideTime.World", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerInsideTimeWorldTest::RunTest(const FString& Parameters)
{
    FTriggerTimeWorld Scope; if (!Scope.Initialize()) return false;
    TGuardValue<uint64> FrameGuard(GFrameCounter, GFrameCounter);
    Scope.World->CreateAISystem(); Scope.World->InitializeActorsForPlay(FURL()); Scope.World->BeginPlay();
    auto* Level = Scope.World->SpawnActor<ARedFactionImportedLevelActor>();
    auto* A = Scope.World->SpawnActor<ACharacter>(); auto* B = Scope.World->SpawnActor<ACharacter>();
    if (!Level || !A || !B) return false;
    Level->bImportOnBeginPlay = false;
    for (auto* Character : {A, B})
    {
        Character->SetActorLocation(FVector(10000, 0, 0));
        Character->SetActorTickEnabled(false); Character->GetCharacterMovement()->SetComponentTickEnabled(false);
        auto* Capsule = Character->GetCapsuleComponent(); Capsule->SetGenerateOverlapEvents(true);
        Capsule->SetCollisionEnabled(ECollisionEnabled::QueryOnly); Capsule->SetCollisionObjectType(ECC_Pawn);
        Capsule->SetCollisionResponseToAllChannels(ECR_Ignore); Capsule->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
    }
    auto& Trigger = Level->ImportedLevel.Triggers.AddDefaulted_GetRef();
    Trigger.TriggerUid = 6001; Trigger.ClassName = TEXT("Trigger Inside"); Trigger.bUseBoxVolume = true;
    Trigger.BoxExtent = FVector(200); Trigger.InsideTimeSeconds = 1; Trigger.ResetsCount = -1;
    Trigger.bNpcActivates = true; Trigger.NpcActivationMode = 1; Trigger.LinkedIds = {8001};
    auto& Event = Level->ImportedLevel.Events.AddDefaulted_GetRef(); Event.EventUid = 8001; Event.Kind = ERedFactionLevelEventKind::Delay;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay = true;
    Level->InitializeRuntimeLightStates(); Level->InitializeRuntimeMissionStates(); Level->InitializeRuntimeTriggerStates();
    Level->RebuildImportedSceneInteractions();
    if (!TestEqual(TEXT("Trigger Inside gets a spatial interaction"), Level->SceneInteractions.Num(), 1)) return false;
    Scope.World->GetWorldSettings()->NotifyBeginPlay();
    A->SetActorLocation(FVector::ZeroVector);
    TestTrue(TEXT("First actor has a real collision overlap"), Level->SceneInteractionVolumes[0]->IsOverlappingActor(A));
    TestEqual(TEXT("First real overlap arms shared InsideTime"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(1000));
    Level->AdvanceImportedTriggerClock(.5f); ++GFrameCounter;
    B->SetActorLocation(FVector(50, 0, 0));
    TestTrue(TEXT("Second actor has a real collision overlap"), Level->SceneInteractionVolumes[0]->IsOverlappingActor(B));
    TestEqual(TEXT("Second real entry does not restart the first actor's interval"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(1000));
    Level->AdvanceImportedTriggerClock(.5f); ++GFrameCounter;
    TestEqual(TEXT("Second actor can complete the trigger's original timer"), Level->TestImportedTriggerEntity(0, B, false), EQuery::Ready);
    TestEqual(TEXT("Shared timer routes the real mission activation once"), Level->RuntimeTriggerStatePayload.States[0].ActivationCount, 1);
    TestEqual(TEXT("Same-frame query is rejected before it can rearm"), Level->TestImportedTriggerEntity(0, A, false), EQuery::Rejected);
    TestEqual(TEXT("Same-frame query leaves timer disarmed"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(-1));
    ++GFrameCounter; A->SetActorLocation(FVector(10000, 0, 0));
    Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Remaining stationary occupant starts the next interval"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(2000));
    Level->bImportedWorldPaused = true; Level->AdvanceImportedTriggerClock(5); Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Pause freezes the trigger game clock"), Level->ImportedTriggerClockMilliseconds, 1000.0);
    Level->bImportedWorldPaused = false; Level->AdvanceImportedTriggerClock(1); ++GFrameCounter; Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("Stationary remaining occupant completes after resume"), Level->RuntimeTriggerStatePayload.States[0].ActivationCount, 2);

    Trigger.bUseKeyRequired = true; ++GFrameCounter; FText Status;
    TestTrue(TEXT("Explicit Use can arm InsideTime"), Level->TryUseImportedSceneInteraction(B, 100, Status));
    Level->AdvanceImportedTriggerClock(1); ++GFrameCounter; Level->UpdatePendingImportedTriggerActivations();
    TestEqual(TEXT("A single Use does not become persistent explicit-use authority"), Level->RuntimeTriggerStatePayload.States[0].ActivationCount, 2);
    TestEqual(TEXT("Physical mode fails eligibility and resets the Use timer"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(-1));
    TestTrue(TEXT("New explicit query rearms"), Level->TryUseImportedSceneInteraction(B, 100, Status));
    const int64 UseDeadline = Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds();
    Level->AdvanceImportedTriggerClock(.5f); ++GFrameCounter;
    TestTrue(TEXT("Repeated Use waits without restarting"), Level->TryUseImportedSceneInteraction(B, 100, Status));
    TestEqual(TEXT("Repeated Use retains deadline"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), UseDeadline);
    Level->AdvanceImportedTriggerClock(.5f); ++GFrameCounter;
    TestTrue(TEXT("A current explicit query completes the interval"), Level->TryUseImportedSceneInteraction(B, 100, Status));
    TestEqual(TEXT("Explicit completion activates once"), Level->RuntimeTriggerStatePayload.States[0].ActivationCount, 3);
    ++GFrameCounter; Level->TestImportedTriggerEntity(0, B, true);
    TestEqual(TEXT("Outside query from another actor resets shared timer"), Level->TestImportedTriggerEntity(0, A, true), EQuery::Rejected);
    TestEqual(TEXT("No activator owns the timer cancellation"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(-1));
    Level->TestImportedTriggerEntity(0, B, true); Trigger.NpcActivationMode = 2;
    const int64 BeforeSkip = Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds();
    Level->TestImportedTriggerEntity(0, A, false);
    TestEqual(TEXT("Unlinked policy-2 physical pair is filtered without resetting the timer"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), BeforeSkip);
    Trigger.NpcActivationMode = 1; Trigger.bUseKeyRequired = false; Trigger.LinkedIds.Reset();
    Level->SceneInteractions[0].LinkedIds.Reset(); Level->RuntimeTriggerInsideTimes[0].Reset(); ++GFrameCounter;
    TestEqual(TEXT("An empty-link trigger still arms InsideTime"), Level->TestImportedTriggerEntity(0, B, false), EQuery::Waiting);
    Level->AdvanceImportedTriggerClock(1); ++GFrameCounter;
    TestEqual(TEXT("Empty-link trigger commits after InsideTime like retail 10410"), Level->TestImportedTriggerEntity(0, B, false), EQuery::Ready);
    TestEqual(TEXT("Empty target list does not prevent count/cooldown lifecycle"), Level->RuntimeTriggerStatePayload.States[0].ActivationCount, 4);
    Level->AppliedImportedLevelDescriptor.Generation = 2; Level->InitializeRuntimeTriggerStates();
    TestEqual(TEXT("Replacement generation starts with disarmed InsideTime"), Level->RuntimeTriggerInsideTimes[0].GetDeadlineMilliseconds(), int64(-1));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionTriggerInsideTimeRetailTest,
    "UnrealRed.Mission.TriggerInsideTime.RetailRouting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRedFactionTriggerInsideTimeRetailTest::RunTest(const FString& Parameters)
{
    FTriggerTimeWorld Scope; if (!Scope.Initialize()) return false;
    FString Error;
    auto* Install = Scope.Instance->GetSubsystem<URedFactionInstallSubsystem>();
    if (!Install || !TestTrue(TEXT("Retail install selected"), Install->SetRuntimeInstallRootOverride(FPaths::Combine(FPaths::ProjectDir(), TEXT("Red Faction")), Error))) return false;
    auto* Level = Scope.World->SpawnActor<ARedFactionImportedLevelActor>(); if (!Level) return false;
    int32 PositiveInsideCount = 0;
    for (const FString Name : {TEXT("L11S2.rfl"), TEXT("L13S3.rfl"), TEXT("L14S1.rfl")})
    {
        FRedFactionLevelGeometry Geometry;
        if (!TestTrue(*FString::Printf(TEXT("Parse retail %s: %s"), *Name, *Error), URedFactionImportLibrary::LoadVirtualLevel(Scope.Instance, Name, Geometry, Error))) return false;
        Level->ImportedLevel = MoveTemp(Geometry);
        Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1); Level->bImportedLevelReadyForNetworkGameplay = true;
        Level->InitializeRuntimeTriggerStates(); Level->RebuildImportedSceneInteractions();
        for (int32 Index = 0; Index < Level->ImportedLevel.Triggers.Num(); ++Index)
        {
            const auto& Trigger = Level->ImportedLevel.Triggers[Index];
            if (!Trigger.bAutoTrigger && !Trigger.bActivateOnLevelStart)
                TestTrue(*FString::Printf(TEXT("Spatial retail trigger %lld (%s) is routed by flags"), Trigger.TriggerUid, *Trigger.ClassName),
                    Level->SceneInteractions.ContainsByPredicate([Index](const auto& Interaction) { return Interaction.SourceTriggerIndex == Index; }));
            if (Trigger.InsideTimeSeconds <= 0) continue;
            ++PositiveInsideCount;
            TestFalse(TEXT("Positive retail InsideTime records use the spatial flag path"), Trigger.bAutoTrigger || Trigger.bActivateOnLevelStart);
            TestTrue(*FString::Printf(TEXT("%s trigger %lld (%s) has a live interaction even when disabled"), *Name, Trigger.TriggerUid, *Trigger.ClassName),
                Level->SceneInteractions.ContainsByPredicate([Index](const auto& Interaction) { return Interaction.SourceTriggerIndex == Index; }));
        }
    }
    TestEqual(TEXT("All eleven authored positive InsideTime records are covered"), PositiveInsideCount, 11);
    return !HasAnyErrors();
}
#endif
