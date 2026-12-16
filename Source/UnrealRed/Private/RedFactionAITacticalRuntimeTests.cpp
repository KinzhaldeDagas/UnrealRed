#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"
#include "RedFactionImportedLevelActor.h"
#include "RedFactionWeaponPickupActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AI/NavigationSystemBase.h"
#include "AI/Navigation/NavQueryFilter.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include <limits>

class FRedFactionAITacticalFixtureBody
{
public:
    static void Initialize(ARedFactionBrowserCharacter* Body)
    {
        Body->bPreviewEnemy = true;
        Body->AIPipeline = ERedFactionAIPipeline::Unreal;
        Body->bLifeInitialized = true;
        Body->CurrentLife = Body->MaximumLife = 100.0f;
    }
};

namespace
{
    struct FScopedAITacticalWorld
    {
        UGameInstance* Instance = nullptr;
        UWorld* World = nullptr;
        ARedFactionAIController* Controller = nullptr;
        ACharacter* Body = nullptr;

        bool Initialize()
        {
            Instance = NewObject<UGameInstance>(GEngine);
            Instance->InitializeStandalone(FName(*FGuid::NewGuid().ToString(EGuidFormats::Digits)));
            World = Instance->GetWorld();
            if (!World) { return false; }
            World->CreateAISystem();
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            auto* BrowserBody = World->SpawnActor<ARedFactionBrowserCharacter>();
            Body = BrowserBody;
            Controller = World->SpawnActor<ARedFactionAIController>();
            if (!Body || !Controller) { return false; }
            FRedFactionAITacticalFixtureBody::Initialize(BrowserBody);
            Body->SetActorLocation(FVector(0, 0, 96));
            Body->GetCapsuleComponent()->SetCapsuleSize(42, 96);
            Body->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
            Controller->Possess(Body);
            Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
            Controller->DispatchBeginPlay();
            return true;
        }

        ACharacter* Player(const FVector& Location)
        {
            ACharacter* Pawn = World->SpawnActor<ACharacter>();
            APlayerController* PlayerController = World->SpawnActor<APlayerController>();
            if (!Pawn || !PlayerController) { return nullptr; }
            Pawn->SetActorLocation(Location);
            Pawn->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
            PlayerController->Possess(Pawn);
            Pawn->SetPlayerState(World->SpawnActor<APlayerState>());
            return Pawn;
        }

        UBoxComponent* Blocker(const FVector& Center, const FVector& Extent)
        {
            AActor* Actor = World->SpawnActor<AActor>();
            UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
            Actor->SetRootComponent(Box);
            Actor->AddInstanceComponent(Box);
            Box->SetBoxExtent(Extent);
            Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->SetCanEverAffectNavigation(false);
            Box->RegisterComponent();
            Actor->SetActorLocation(Center);
            return Box;
        }

        UNavigationSystemV1* BuildNavigation()
        {
            AActor* Floor = World->SpawnActor<AActor>();
            UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Floor);
            Floor->SetRootComponent(Mesh);
            Floor->AddInstanceComponent(Mesh);
            Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
            if (!Mesh->GetStaticMesh()) { return nullptr; }
            Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
            Mesh->SetCollisionResponseToAllChannels(ECR_Block);
            Mesh->SetMobility(EComponentMobility::Static);
            Mesh->SetWorldTransform(FTransform(FQuat::Identity, FVector(0, 0, -10), FVector(44, 44, 0.2)));
            Mesh->RegisterComponent();
            ANavMeshBoundsVolume* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
            UBoxComponent* BoundsBox = NewObject<UBoxComponent>(Bounds);
            Bounds->AddInstanceComponent(BoundsBox);
            BoundsBox->SetupAttachment(Bounds->GetRootComponent());
            BoundsBox->SetBoxExtent(FVector(2400, 2400, 500));
            BoundsBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            BoundsBox->SetCanEverAffectNavigation(false);
            BoundsBox->RegisterComponent();
            FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
            UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
            if (!Navigation) { return nullptr; }
            Navigation->OnNavigationBoundsUpdated(Bounds);
            ANavigationData* Data = Navigation->GetDefaultNavDataInstance(FNavigationSystem::Create);
            if (!Data) { return nullptr; }
            // Exercise the shipped runtime-generation policy, not an editor-only
            // override that could conceal unavailable navigation in imported maps.
            if (!Data->SupportsRuntimeGeneration()) { return nullptr; }
            Navigation->ReleaseInitialBuildingLock();
            Navigation->Build();
            Data->EnsureBuildCompletion();
            return Navigation;
        }

        ~FScopedAITacticalWorld()
        {
            if (Instance) { Instance->Shutdown(); }
            if (World && GEngine)
            {
                GEngine->ShutdownWorldNetDriver(World);
                World->DestroyWorld(true);
                World->SetPhysicsScene(nullptr);
                GEngine->DestroyWorldContext(World);
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIControllerObservationTest,
    "UnrealRed.AI.Alt.ObservationFairness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIControllerObservationTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FScopedAITacticalWorld Fixture;
    if (!TestTrue(TEXT("The real perception fixture initializes"), Fixture.Initialize())) { return false; }
    ACharacter* Remembered = Fixture.Player(FVector(1000, 0, 96));
    ACharacter* Heard = Fixture.Player(FVector(1200, 0, 96));
    if (!Remembered || !Heard) { AddError(TEXT("Player targets failed to spawn")); return false; }
    URedFactionAIPerceptionComponent* Perception = Fixture.Controller->AIPerceptionComponent;
    const auto Sense = [&](AActor* Target, const UAISense& Type, const FVector& Location, FAIStimulus::FResult Result)
    {
        Perception->RegisterStimulus(Target, FAIStimulus(Type, 1.0f, Location, FVector::ZeroVector, Result));
        Perception->ProcessStimuli();
    };
    Sense(Remembered, *GetDefault<UAISense_Sight>(), Remembered->GetActorLocation(), FAIStimulus::SensingSucceeded);
    Sense(Remembered, *GetDefault<UAISense_Sight>(), Remembered->GetActorLocation(), FAIStimulus::SensingFailed);
    Sense(Heard, *GetDefault<UAISense_Hearing>(), Heard->GetActorLocation(), FAIStimulus::SensingSucceeded);
    TestTrue(TEXT("UE retains the lost sight observation as known"), Perception->HasAnyActiveStimulus(*Remembered));
    TestFalse(TEXT("Lost sight is not a current stimulus"), Perception->HasAnyCurrentStimulus(*Remembered));
    TestEqual(TEXT("A fresh sound beats the nearby merely remembered target"),
        Fixture.Controller->ResolveUnrealCombatTarget(4200), static_cast<APawn*>(Heard));
    const FVector StoredLocation = Fixture.Controller->ThreatMemoryByPawn.FindChecked(Heard).LastKnownLocation;
    Heard->SetActorLocation(FVector(-1800, 1500, 96));
    Sense(Heard, *GetDefault<UAISense_Hearing>(), FAISystem::InvalidLocation, FAIStimulus::SensingSucceeded);
    TestTrue(TEXT("Invalid sensory coordinates never substitute the unseen live pawn"),
        Fixture.Controller->ThreatMemoryByPawn.FindChecked(Heard).LastKnownLocation.Equals(StoredLocation, 0.0));
    FVector BrokenLocation = FVector::ZeroVector;
    BrokenLocation.X = std::numeric_limits<double>::quiet_NaN();
    Sense(Heard, *GetDefault<UAISense_Hearing>(), BrokenLocation, FAIStimulus::SensingSucceeded);
    TestTrue(TEXT("Nonfinite sensory coordinates preserve the last valid observation"),
        Fixture.Controller->ThreatMemoryByPawn.FindChecked(Heard).LastKnownLocation.Equals(StoredLocation, 0.0));
    Sense(Heard, *GetDefault<UAISense_Sight>(), FAISystem::InvalidLocation, FAIStimulus::SensingSucceeded);
    TestFalse(TEXT("Invalid successful sight cannot reveal a cached target's live transform"),
        Fixture.Controller->HasUnrealLineOfSightTo(Heard));
    Fixture.Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    Sense(Heard, *GetDefault<UAISense_Hearing>(), Heard->GetActorLocation(), FAIStimulus::SensingSucceeded);
    TestTrue(TEXT("Original does not acquire Unreal sensory memory"), Fixture.Controller->ThreatMemoryByPawn.IsEmpty());
    TestNull(TEXT("Original never enters Unreal target selection"), Fixture.Controller->ResolveUnrealCombatTarget(4200));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIControllerTacticalRuntimeTest,
    "UnrealRed.AI.Alt.TacticalNavigationRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIControllerTacticalRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FScopedAITacticalWorld Fixture;
    if (!TestTrue(TEXT("The tactical world initializes"), Fixture.Initialize())) { return false; }
    ARedFactionAIController* Controller = Fixture.Controller;
    const FVector ThreatEye(1000, 0, 160);
    UBoxComponent* Wall = Fixture.Blocker(FVector(100, 0, 40), FVector(20, 150, 40));
    TestFalse(TEXT("A low wall that blocks a knee ray leaves the actual chest and eyes exposed"),
        Controller->IsUnrealTacticalCover(FVector::ZeroVector, ThreatEye, nullptr));
    Wall->SetBoxExtent(FVector(20, 150, 120));
    Wall->GetOwner()->SetActorLocation(FVector(100, 0, 120));
    TestTrue(TEXT("Tall world geometry shields both sides of the chest and eyes"),
        Controller->IsUnrealTacticalCover(FVector::ZeroVector, ThreatEye, nullptr));
    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ACharacter* Peer = Fixture.World->SpawnActor<ACharacter>();
    Peer->GetCapsuleComponent()->SetCapsuleSize(120, 180);
    Peer->SetActorLocation(FVector(100, 0, 180));
    TestFalse(TEXT("A nearby pawn can never count as hard cover"),
        Controller->IsUnrealTacticalCover(FVector::ZeroVector, ThreatEye, nullptr));
    Peer->Destroy();
    TestEqual(TEXT("The shipped Recast configuration supports freshly streamed collision"),
        GetDefault<ARecastNavMesh>()->GetRuntimeGenerationMode(), ERuntimeGenerationType::Dynamic);
    UNavigationSystemV1* Navigation = Fixture.BuildNavigation();
    if (!TestNotNull(TEXT("The fixture builds real navigation"), Navigation)) { return false; }
    FNavLocation Projected;
    if (!TestTrue(TEXT("The real floor admits the controlled agent"),
        Navigation->ProjectPointToNavigation(FVector(0, 0, 0), Projected, FVector(100, 100, 150)))) { return false; }
    FRedFactionAltAICombatDecision Decision;
    Decision.Intent = ERedFactionAltAITacticalIntent::TakeCover;
    Decision.bPreferCover = true;
    Decision.PreferredRangeCentimeters = 700;
    FVector Destination;
    TestFalse(TEXT("An open navigable floor offers no genuine cover destination"),
        Controller->FindUnrealTacticalLocation(ThreatEye, nullptr, Decision, Destination));
    Wall->SetBoxExtent(FVector(20, 300, 140));
    Wall->GetOwner()->SetActorLocation(FVector(500, 0, 140));
    Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    TestTrue(TEXT("A reachable tall wall supplies a protective tactical endpoint"),
        Controller->FindUnrealTacticalLocation(ThreatEye, nullptr, Decision, Destination));
    TestTrue(TEXT("The selected cover protects the actual body at its destination"),
        Controller->IsUnrealTacticalCover(Destination, ThreatEye, nullptr));
    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Decision.Intent = ERedFactionAltAITacticalIntent::FlankLeft;
    Decision.bPreferCover = false;
    TestTrue(TEXT("The same open floor offers a complete flank route"),
        Controller->FindUnrealTacticalLocation(ThreatEye, nullptr, Decision, Destination));
    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
        Fixture.World, Fixture.Body->GetNavAgentLocation(), Destination, Controller, Controller->GetDefaultNavigationFilterClass());
    TestTrue(TEXT("The chosen tactical endpoint has a complete real route"), Path && Path->IsValid() && !Path->IsPartial());

    // Scope a filter to this fixture's navdata cache; never mutate a shared CDO.
    ANavigationData* AgentData = Navigation->GetNavDataForProps(
        Fixture.Body->GetNavAgentPropertiesRef(), Fixture.Body->GetNavAgentLocation());
    if (!TestNotNull(TEXT("The controlled agent has matching navigation data"), AgentData)) { return false; }
    FSharedNavQueryFilter BlockedFilter = AgentData->GetDefaultQueryFilter()->GetCopy();
    BlockedFilter->SetExcludeFlags(0xffff);
    AgentData->StoreQueryFilter(UNavigationQueryFilter::StaticClass(), BlockedFilter);
    Controller->DefaultNavigationFilterClass = UNavigationQueryFilter::StaticClass();
    TestFalse(TEXT("Tactical admission honors the controller filter instead of default-nav reachability"),
        Controller->FindUnrealTacticalLocation(ThreatEye, nullptr, Decision, Destination));
    Controller->DefaultNavigationFilterClass = nullptr;
    AgentData->RemoveQueryFilter(UNavigationQueryFilter::StaticClass());

    ACharacter* Target = Fixture.Player(FVector(1500, 0, 96));
    if (!Target) { AddError(TEXT("The investigation target failed to spawn")); return false; }
    Controller->RecordThreatStimulus(Target, Target->GetActorLocation(), false, 0);
    TestTrue(TEXT("A sensory memory starts a complete location investigation"), Controller->UpdateUnrealInvestigation(Target, 50));
    const FAIRequestID FirstRequest = Controller->GetCurrentMoveRequestID();
    const FVector FirstDestination = Controller->InvestigationDestination;
    TestTrue(TEXT("The first investigation owns a real movement request"), FirstRequest.IsValid());
    TestNull(TEXT("Investigation never follows a live actor goal"), Controller->GetPathFollowingComponent()->GetMoveGoal());
    Target->SetActorLocation(FVector(-1600, 1700, 96));
    for (int32 Index = 0; Index < 5; ++Index)
    {
        TestTrue(TEXT("Repeated memory ticks retain their route"), Controller->UpdateUnrealInvestigation(Target, 50));
        TestTrue(TEXT("Repeated memory ticks preserve the real path request id"), Controller->GetCurrentMoveRequestID() == FirstRequest);
        TestTrue(TEXT("Silent target movement cannot change the investigation goal"), Controller->InvestigationDestination.Equals(FirstDestination, 0));
    }
    Controller->RecordThreatStimulus(Target, Target->GetActorLocation(), false, 0);
    TestTrue(TEXT("A fresh sound replans to its newly observed location"), Controller->UpdateUnrealInvestigation(Target, 50));
    TestTrue(TEXT("A new observation replaces the prior request once"), Controller->GetCurrentMoveRequestID() != FirstRequest);
    const FAIRequestID ReplacementRequest = Controller->GetCurrentMoveRequestID();
    // The one-argument constructor accepts flags, not a result code. Success
    // has code zero, which would otherwise construct an unsuccessful result.
    const FPathFollowingResult SuccessfulCompletion(
        EPathFollowingResult::Success, FPathFollowingResultFlags::None);
    TestTrue(TEXT("The completion fixture carries UE's success flag"), SuccessfulCompletion.IsSuccess());
    Controller->OnMoveCompleted(FirstRequest, SuccessfulCompletion);
    TestTrue(TEXT("A stale completion cannot retire the replacement request"), Controller->InvestigationMoveId == ReplacementRequest);
    TestFalse(TEXT("A stale completion cannot claim arrival"), Controller->bInvestigationArrived);
    Fixture.Body->SetActorLocation(Controller->InvestigationDestination + FVector(0, 0, 96));
    Controller->GetPathFollowingComponent()->OnPathFinished(SuccessfulCompletion);
    TestFalse(TEXT("UE resets its completed request id"), Controller->GetCurrentMoveRequestID().IsValid());
    TestTrue(TEXT("The owned completion records successful arrival"), Controller->bInvestigationArrived);
    for (int32 Index = 0; Index < 3; ++Index)
    {
        TestTrue(TEXT("Arrival remains owned until the observation changes or expires"), Controller->UpdateUnrealInvestigation(Target, 50));
        TestFalse(TEXT("Arrival never submits a redundant move request"), Controller->GetCurrentMoveRequestID().IsValid());
    }
    Controller->RecordThreatStimulus(Target, FVector(10000, 0, 96), false, 0);
    TestFalse(TEXT("An off-nav observation cannot publish a partial investigation route"), Controller->UpdateUnrealInvestigation(Target, 50));
    TestEqual(TEXT("Unreachable observation leaves no live actor pursuit"), Controller->GetMoveStatus(), EPathFollowingStatus::Idle);
    Controller->RecordThreatStimulus(Target, FVector(1000, -1000, 96), false, 0);
    TestTrue(TEXT("A later valid observation starts a replacement investigation"), Controller->UpdateUnrealInvestigation(Target, 50));
    TestTrue(TEXT("The expiry fixture has an actual active request"), Controller->GetCurrentMoveRequestID().IsValid());
    Controller->ThreatMemoryByPawn.FindChecked(Target).LastSensedTimeSeconds =
        Fixture.World->GetTimeSeconds() - FRedFactionAIPipelineProfile::ForPipeline(ERedFactionAIPipeline::Unreal).ThreatMemorySeconds - 1;
    TestFalse(TEXT("Expired memory ends investigation"), Controller->UpdateUnrealInvestigation(Target, 50));
    TestEqual(TEXT("Expired investigation stops its own movement"), Controller->GetMoveStatus(), EPathFollowingStatus::Idle);

    Controller->RecordThreatStimulus(Target, FVector(1000, -1000, 96), false, 0);
    TestTrue(TEXT("The abort callback fixture owns a live investigation"), Controller->UpdateUnrealInvestigation(Target, 50));
    const FAIRequestID AbortedRequest = Controller->GetCurrentMoveRequestID();
    const FVector CallbackObservation(0, 1000, 96);
    FAIRequestID CallbackRequest = FAIRequestID::InvalidRequest;
    bool bCallbackStartedInvestigation = false;
    const FDelegateHandle CallbackHandle = Controller->GetPathFollowingComponent()->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == AbortedRequest && Result.Code == EPathFollowingResult::Aborted)
            {
                Controller->RecordThreatStimulus(Target, CallbackObservation, false, 0);
                bCallbackStartedInvestigation = Controller->UpdateUnrealInvestigation(Target, 50);
                CallbackRequest = Controller->GetCurrentMoveRequestID();
            }
        });
    Controller->ClearUnrealInvestigation();
    Controller->GetPathFollowingComponent()->OnRequestFinished.Remove(CallbackHandle);
    TestTrue(TEXT("Actual UE abort completion can start a new investigation"), bCallbackStartedInvestigation);
    TestTrue(TEXT("The callback owns a distinct live request"), CallbackRequest.IsValid() && CallbackRequest != AbortedRequest);
    TestTrue(TEXT("An outer clear cannot erase callback replacement ownership"), Controller->InvestigationMoveId == CallbackRequest);
    TestTrue(TEXT("The callback's sensory observation survives the outer clear"), Controller->InvestigationObservation.Equals(CallbackObservation));
    TestTrue(TEXT("The next investigation update retains the callback's route"), Controller->UpdateUnrealInvestigation(Target, 50));
    TestTrue(TEXT("The callback route is not aborted and restarted on the next update"), Controller->GetCurrentMoveRequestID() == CallbackRequest);
    Controller->ClearUnrealInvestigation();

    Controller->RecordThreatStimulus(Target, FVector(1000, -1000, 96), false, 0);
    TestTrue(TEXT("Observation replacement starts with a live investigation"), Controller->UpdateUnrealInvestigation(Target, 50));
    const FAIRequestID BeforeOuterUpdate = Controller->GetCurrentMoveRequestID();
    FAIRequestID NewerCallbackRequest = FAIRequestID::InvalidRequest;
    const FDelegateHandle UpdateCallbackHandle = Controller->GetPathFollowingComponent()->OnRequestFinished.AddLambda(
        [&](FAIRequestID RequestID, const FPathFollowingResult& Result)
        {
            if (RequestID == BeforeOuterUpdate && Result.Code == EPathFollowingResult::Aborted)
            {
                Controller->RecordThreatStimulus(Target, CallbackObservation, false, 0);
                TestTrue(TEXT("An update's abort callback starts its newer observation"), Controller->UpdateUnrealInvestigation(Target, 50));
                NewerCallbackRequest = Controller->GetCurrentMoveRequestID();
            }
        });
    Controller->RecordThreatStimulus(Target, FVector(1000, 1000, 96), false, 0);
    TestTrue(TEXT("The outer update retains the newer callback investigation"), Controller->UpdateUnrealInvestigation(Target, 50));
    Controller->GetPathFollowingComponent()->OnRequestFinished.Remove(UpdateCallbackHandle);
    TestTrue(TEXT("The update callback owns a new live route"), NewerCallbackRequest.IsValid() && NewerCallbackRequest != BeforeOuterUpdate);
    TestTrue(TEXT("The outer update cannot overwrite the callback's request"), Controller->InvestigationMoveId == NewerCallbackRequest && Controller->GetCurrentMoveRequestID() == NewerCallbackRequest);
    TestTrue(TEXT("The outer update cannot restore its older captured observation"), Controller->InvestigationObservation.Equals(CallbackObservation));
    Controller->ClearUnrealInvestigation();
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original cannot submit Unreal tactical movement"), Controller->FindUnrealTacticalLocation(ThreatEye, nullptr, Decision, Destination));
    TestFalse(TEXT("Original cannot investigate Unreal memory"), Controller->UpdateUnrealInvestigation(Target, 50));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIWeaponScavengingRuntimeTest,
    "UnrealRed.AI.Alt.WeaponScavengingRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIWeaponScavengingRuntimeTest::RunTest(const FString& Parameters)
{
    static_cast<void>(Parameters);
    FScopedAITacticalWorld Fixture;
    if (!TestTrue(TEXT("The scavenging world initializes"), Fixture.Initialize()) ||
        !TestNotNull(TEXT("Scavenging uses actual dynamic navigation"), Fixture.BuildNavigation())) { return false; }
    Fixture.Controller->UnPossess();
    Fixture.Body->Destroy();
    ARedFactionImportedLevelActor* Level = Fixture.World->SpawnActor<ARedFactionImportedLevelActor>();
    if (!Level) { return false; }
    // This fixture owns a coherent ready source snapshot; the real collision
    // floor above supplies navigation. ImportNow replacement is covered by the
    // separate dropped-weapon ownership integration fixture.
    Level->ImportedLevel.LogicalFileName = TEXT("weapon_scavenging_fixture.rfl");
    Level->bCreateCollision = false;
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(1);
    Level->bImportedLevelReadyForNetworkGameplay = true;
    if (!TestTrue(TEXT("The pickup owner passes the actual imported readiness contract"),
        Level->IsImportedLevelReadyForNetworkGameplay())) { return false; }
    const auto MakeEnemy = [&](const FVector& Location)
    {
        ARedFactionBrowserCharacter* Enemy = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
        if (Enemy)
        {
            Enemy->SetActorLocation(Location);
            Enemy->GetCapsuleComponent()->SetCapsuleSize(42, 96);
            Enemy->GetCapsuleComponent()->SetCanEverAffectNavigation(false);
            Enemy->bPreviewEnemy = true;
            Enemy->AIPipeline = ERedFactionAIPipeline::Unreal;
            Enemy->bLifeInitialized = true;
            Enemy->CurrentLife = Enemy->MaximumLife = 100;
            Enemy->PreviewEnemyLevelActor = Level;
        }
        return Enemy;
    };
    ARedFactionBrowserCharacter* Enemy = MakeEnemy(FVector(0, 0, 96));
    if (!Enemy) { return false; }
    Fixture.Body = Enemy;
    ARedFactionAIController* Controller = Fixture.Controller;
    Controller->Possess(Enemy);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    TestTrue(TEXT("An unarmed live synthetic enemy is admitted"), Enemy->IsEligibleForAltAIWeaponRecovery());
    FRedFactionDroppedWeaponPickup Drop;
    Drop.WeaponName = TEXT("12mm handgun");
    Drop.ItemClassName = TEXT("handgun");
    Drop.PickupCount = 24;
    Drop.SpawnTransform = FTransform(FVector(800, 0, 40));
    ARedFactionWeaponPickupActor* Pickup = Level->SpawnDroppedWeaponPickup(Drop);
    if (!TestNotNull(TEXT("The real level factory registers the dropped weapon"), Pickup)) { return false; }
    float Gain = 0;
    if (!TestTrue(TEXT("The decoded dropped weapon provides a real inventory benefit"), Pickup->TryEvaluateAltAIRecovery(Enemy, Gain))) { return false; }
    TestTrue(TEXT("Visible local drops pass the eye observation"), Controller->CanObserveScavengingPickup(Pickup));
    UBoxComponent* Wall = Fixture.Blocker(FVector(400, 0, 100), FVector(30, 200, 160));
    TestFalse(TEXT("An opaque wall blocks pickup observation"), Controller->CanObserveScavengingPickup(Pickup));
    TestFalse(TEXT("A wall-hidden drop cannot start a scavenging route"), Controller->UpdateUnrealWeaponScavenging());
    Wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Controller->SetControlRotation(FRotator(0, 180, 0));
    Controller->NextScavengingObservationTime = 0;
    TestFalse(TEXT("A drop behind the eyes cannot be discovered"), Controller->UpdateUnrealWeaponScavenging());
    Controller->SetControlRotation(FRotator::ZeroRotator);
    Controller->NextScavengingObservationTime = 0;
    if (!TestTrue(TEXT("A visible useful drop starts a complete real route"), Controller->UpdateUnrealWeaponScavenging())) { return false; }
    const FAIRequestID FirstRequest = Controller->GetCurrentMoveRequestID();
    const uint32 FirstLease = Controller->ScavengingLeaseGeneration;
    TestTrue(TEXT("Scavenging owns a real request"), FirstRequest.IsValid());
    TestNull(TEXT("Scavenging never tracks a live actor goal"), Controller->GetPathFollowingComponent()->GetMoveGoal());
    for (int32 Index = 0; Index < 5; ++Index)
    {
        TestTrue(TEXT("Continuous approach retains ownership"), Controller->UpdateUnrealWeaponScavenging());
        TestTrue(TEXT("Continuous approach preserves the request id"), Controller->GetCurrentMoveRequestID() == FirstRequest);
        TestEqual(TEXT("Continuous approach preserves the pickup token"), Controller->ScavengingLeaseGeneration, FirstLease);
    }
    ARedFactionBrowserCharacter* OtherEnemy = MakeEnemy(FVector(0, 150, 96));
    uint32 OtherLease = 0;
    TestFalse(TEXT("A competing enemy cannot claim the same leased drop"), Pickup->TryReserveForAltAI(OtherEnemy, 3, OtherLease));
    Drop.SpawnTransform.SetLocation(FVector(1000, 250, 40));
    ARedFactionWeaponPickupActor* OtherPickup = Level->SpawnDroppedWeaponPickup(Drop);
    ARedFactionAIController* OtherController = Fixture.World->SpawnActor<ARedFactionAIController>();
    if (!OtherPickup || !OtherController || !OtherEnemy) { return false; }
    OtherController->Possess(OtherEnemy);
    OtherController->DispatchBeginPlay();
    OtherController->SetControlRotation(FRotator::ZeroRotator);
    TestTrue(TEXT("A contending enemy can choose another available drop"), OtherController->UpdateUnrealWeaponScavenging());
    TestTrue(TEXT("A foreign lease is excluded before endpoint selection"), OtherController->ScavengingPickup.Get() == OtherPickup);
    TestTrue(TEXT("The first enemy keeps its original claim"), Pickup->IsReservedByAltAI(Enemy, FirstLease));
    OtherController->ClearUnrealWeaponScavenging();
    OtherController->Destroy();
    OtherPickup->Destroy();
    Enemy->bPreviewEnemyHasCombatTarget = true;
    TestFalse(TEXT("Combat priority interrupts scavenging immediately"), Controller->UpdateUnrealWeaponScavenging());
    TestFalse(TEXT("Combat interruption releases the claim"), Pickup->IsReservedByAltAI(Enemy, FirstLease));
    TestFalse(TEXT("Combat interruption stops its owned request"), Controller->GetCurrentMoveRequestID().IsValid());
    Enemy->bPreviewEnemyHasCombatTarget = false;
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("An eligible post-combat enemy can reclaim a visible drop"), Controller->UpdateUnrealWeaponScavenging());
    const uint32 BeforePauseLease = Controller->ScavengingLeaseGeneration;
    Enemy->SetPreviewWorldPaused(true);
    TestFalse(TEXT("Character-only pause releases its path immediately"), Controller->GetCurrentMoveRequestID().IsValid());
    Enemy->SetPreviewWorldPaused(false);
    TestFalse(TEXT("Unpausing without advancing time cannot revive the old claim"), Pickup->IsReservedByAltAI(Enemy, BeforePauseLease));
    TestFalse(TEXT("Unpausing leaves the old route invalid"), Controller->GetCurrentMoveRequestID().IsValid());
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("A new observation after unpause creates a fresh claim"), Controller->UpdateUnrealWeaponScavenging());
    Level->AppliedImportedLevelDescriptor = Level->BuildImportedLevelDescriptor(2);
    TestFalse(TEXT("A changed level generation invalidates the current approach"), Controller->UpdateUnrealWeaponScavenging());
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("A fresh observation starts a new generation-stamped claim"), Controller->UpdateUnrealWeaponScavenging());
    const FAIRequestID ScavengingRequest = Controller->GetCurrentMoveRequestID();
    Controller->MoveToLocation(FVector(0, -800, 0), 20, true, true, false, false, nullptr, false);
    const FAIRequestID ForeignRequest = Controller->GetCurrentMoveRequestID();
    TestTrue(TEXT("A replacement movement request is distinct"), ForeignRequest.IsValid() && ForeignRequest != ScavengingRequest);
    Controller->ClearUnrealWeaponScavenging();
    TestTrue(TEXT("Scavenging cleanup never stops newer movement"), Controller->GetCurrentMoveRequestID() == ForeignRequest);
    Controller->StopMovement();
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("A final visible claim begins"), Controller->UpdateUnrealWeaponScavenging());
    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    TestFalse(TEXT("Original transition releases the dropped weapon"), Controller->ScavengingPickup.IsValid());
    TestFalse(TEXT("Original cannot discover or approach weapons"), Controller->UpdateUnrealWeaponScavenging());
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Enemy->bPreviewEnemyHasOriginalSourceEntity = true;
    TestFalse(TEXT("Authored mission entities cannot scavenge"), Controller->UpdateUnrealWeaponScavenging());
    Enemy->bPreviewEnemyHasOriginalSourceEntity = false;
    Controller->NextScavengingObservationTime = 0;
    TestTrue(TEXT("Synthetic eligibility restores a valid approach"), Controller->UpdateUnrealWeaponScavenging());
    Enemy->CurrentLife = 0;
    TestFalse(TEXT("Death releases the approach"), Controller->UpdateUnrealWeaponScavenging());
    TestFalse(TEXT("Death leaves no reservation owner"), Controller->ScavengingPickup.IsValid());
    Enemy->CurrentLife = 100;
    Controller->NextScavengingObservationTime = 0;
    if (!TestTrue(TEXT("The physical approach starts from an actual valid claim"),
        Controller->UpdateUnrealWeaponScavenging())) { return false; }
    const FVector ApproachStart = Enemy->GetActorLocation();
    const FAIRequestID ApproachRequest = Controller->GetCurrentMoveRequestID();
    UCharacterMovementComponent* Movement = Enemy->GetCharacterMovement();
    UPathFollowingComponent* Following = Controller->GetPathFollowingComponent();
    // Step the actual UE components explicitly. This keeps unconfigured visual
    // animation/ambient acting out of a navigation-and-inventory fixture and
    // prevents an automatic tick from advancing either component twice.
    Enemy->SetActorTickEnabled(false);
    Movement->SetComponentTickEnabled(false);
    Following->SetComponentTickEnabled(false);
    Movement->SetMovementMode(MOVE_Walking);
    Movement->MaxWalkSpeed = 450;
    Movement->bOrientRotationToMovement = true;
    for (int32 Frame = 0; Frame < 240 && Enemy->OwnedWeapons.IsEmpty(); ++Frame)
    {
        constexpr float Step = 1.0f / 30.0f;
        Fixture.World->Tick(LEVELTICK_All, Step);
        Controller->UpdateUnrealWeaponScavenging();
        Following->TickComponent(Step, LEVELTICK_All, &Following->PrimaryComponentTick);
        Movement->TickComponent(Step, LEVELTICK_All, &Movement->PrimaryComponentTick);
        if (Enemy->OwnedWeapons.IsEmpty() && Controller->ScavengingPickup.IsValid())
        {
            TestTrue(TEXT("Physical approach does not replace its movement request"),
                Controller->GetCurrentMoveRequestID() == ApproachRequest || Controller->bScavengingArrived);
        }
    }
    Controller->UpdateUnrealWeaponScavenging();
    TestTrue(TEXT("UE navigation and movement physically approach the drop"),
        FVector::Dist2D(ApproachStart, Enemy->GetActorLocation()) > 500);
    TestEqual(TEXT("Physical contact commits exactly one recovered weapon"), Enemy->OwnedWeapons.Num(), 1);
    TestFalse(TEXT("Physical collection retires the pickup claim"), Controller->ScavengingPickup.IsValid());
    TestFalse(TEXT("The recovered dynamic pickup is consumed"), IsValid(Pickup) && Pickup->IsPickupActive());
    return !HasAnyErrors();
}
#endif
