#include "RedFactionAIController.h"
#include "RedFactionBrowserCharacter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Perception/AIPerceptionSystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRedFactionAIEnginePerceptionRuntimeTest,
    "UnrealRed.AI.Alt.EnginePerceptionRuntime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRedFactionAIEnginePerceptionRuntimeTest::RunTest(const FString& Parameters)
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
    Fixture.Instance->InitializeStandalone(FName(*(TEXT("rf_engine_perception_") +
        FGuid::NewGuid().ToString(EGuidFormats::Digits))));
    Fixture.World = Fixture.Instance->GetWorld();
    if (!TestNotNull(TEXT("The integration fixture owns a real game world"), Fixture.World)) { return false; }
    Fixture.World->CreateAISystem();
    Fixture.World->InitializeActorsForPlay(FURL());
    Fixture.World->BeginPlay();
    Fixture.World->GetWorldSettings()->NotifyBeginPlay();

    ACharacter* Body = Fixture.World->SpawnActor<ACharacter>();
    auto* Target = Fixture.World->SpawnActor<ARedFactionBrowserCharacter>();
    auto* Controller = Fixture.World->SpawnActor<ARedFactionAIController>();
    auto* Player = Fixture.World->SpawnActor<APlayerController>();
    auto* System = UAIPerceptionSystem::GetCurrent(Fixture.World);
    if (!Body || !Target || !Controller || !Player || !System)
    {
        AddError(TEXT("The live perception actors/system could not be constructed."));
        return false;
    }
    Body->SetActorLocation(FVector(0, 0, 96));
    Target->SetActorLocation(FVector(-1000, 0, 96));
    for (ACharacter* Character : {Body, static_cast<ACharacter*>(Target)})
    {
        Character->SetActorTickEnabled(false);
        Character->GetCharacterMovement()->SetComponentTickEnabled(false);
        Character->GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Ignore);
    }
    Controller->Possess(Body);
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Controller->SetControlRotation(FRotator::ZeroRotator);
    Controller->SetActorTickEnabled(false);
    Player->Possess(Target);
    Player->SetActorTickEnabled(false);
    Target->SetPlayerState(Fixture.World->SpawnActor<APlayerState>());
    if (!TestTrue(TEXT("World BeginPlay and real player possession establish target admission"),
        Controller->HasActorBegunPlay() && Target->HasActorBegunPlay() &&
        Controller->IsEligibleUnrealCombatTarget(Target))) { return false; }

    const auto Advance = [&](const int32 Steps = 10)
    {
        for (int32 Step = 0; Step < Steps; ++Step)
        {
            // Exercise actual world collision, source registration, sense queries,
            // delayed delivery and delegate dispatch. No stimulus is injected and
            // no observation timestamp is written by this fixture. UWorld::Tick
            // itself ticks the perception subsystem at the same game cadence.
            Fixture.World->Tick(LEVELTICK_All, 0.05f);
        }
    };
    FVector Location, Velocity;
    float Age = 0;
    Advance();
    TestFalse(TEXT("A silent player behind the real sight cone is not visible"),
        Controller->HasUnrealLineOfSightTo(Target));
    TestNull(TEXT("An unseen player has no target admission before engine sight succeeds"),
        Controller->ResolveUnrealCombatTarget(5000));

    const FVector FirstSight(1000, 0, 96);
    Target->SetActorLocation(FirstSight);
    Target->GetCharacterMovement()->Velocity = FVector(0, 100, 0);
    Advance();
    if (!TestTrue(TEXT("UE sight queries automatically acquire the unobstructed player"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age))) { return false; }
    TestTrue(TEXT("Real sight delivers the current target position and velocity"),
        Location.Equals(FirstSight, 0.1) && Velocity.Equals(FVector(0, 100, 0), 0.1));
    const FVector NextSight(1100, 180, 96);
    Target->SetActorLocation(NextSight);
    Advance();
    TestTrue(TEXT("Continuous real sight refreshes the accepted observation"),
        Controller->GetUnrealSightObservation(Target, Location, Velocity, Age) && Location.Equals(NextSight, 0.1));

    AActor* Wall = Fixture.World->SpawnActor<AActor>();
    UBoxComponent* Occluder = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Occluder);
    Wall->AddInstanceComponent(Occluder);
    Occluder->SetBoxExtent(FVector(30, 500, 300));
    Occluder->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Occluder->SetCollisionResponseToAllChannels(ECR_Block);
    Occluder->SetCanEverAffectNavigation(false);
    Occluder->RegisterComponent();
    Wall->SetActorLocation(FVector(500, 0, 150));
    Advance();
    TestFalse(TEXT("Actual collision occlusion delivers lost sight"), Controller->HasUnrealLineOfSightTo(Target));
    TestTrue(TEXT("The last unobstructed location survives real sight loss"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age) && Location.Equals(NextSight, 0.1));
    Target->SetActorLocation(FVector(-1300, 600, 96));
    Advance();
    TestTrue(TEXT("A silent unseen move does not change the last real observation"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age) && Location.Equals(NextSight, 0.1));

    const FVector HeardLocation = Target->GetActorLocation();
    Target->NotifyPrimaryFire();
    Advance();
    TestFalse(TEXT("A weapon report never grants sight through the wall or behind the cone"),
        Controller->HasUnrealLineOfSightTo(Target));
    TestTrue(TEXT("The production weapon-fire notification reaches the real hearing sense"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age) && Location.Equals(HeardLocation, 0.1));
    Target->SetActorLocation(FVector(-1500, 800, 96));
    Advance();
    TestTrue(TEXT("Hearing retains its event location as the source silently moves"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age) && Location.Equals(HeardLocation, 0.1));

    Controller->SetAIPipeline(ERedFactionAIPipeline::Original);
    Target->NotifyPrimaryFire();
    Advance();
    TestFalse(TEXT("Original consumes no Unreal hearing memory"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age));
    Controller->SetAIPipeline(ERedFactionAIPipeline::Unreal);
    Advance();
    TestNull(TEXT("A consumed event from disabled Original hearing does not populate the renewed listener"),
        Controller->ResolveUnrealCombatTarget(5000));
    Target->NotifyPrimaryFire();
    Advance();
    TestTrue(TEXT("A new weapon report restores hearing after a real backend roundtrip"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age) &&
        Location.Equals(Target->GetActorLocation(), 0.1));

    Advance(FMath::CeilToInt((FRedFactionAIPipelineProfile::ForPipeline(
        ERedFactionAIPipeline::Unreal).ThreatMemorySeconds + 0.5f) / 0.05f));
    TestFalse(TEXT("Real world time expires a one-shot hearing observation"),
        Controller->GetUnrealLastKnownTargetLocation(Target, Location, Age));
    TestNull(TEXT("Expired hearing is not renewed by repeated target selection"),
        Controller->ResolveUnrealCombatTarget(7000));
    Target->SetActorLocation(FVector(-6000, 0, 96));
    Target->NotifyPrimaryFire();
    Advance();
    TestNull(TEXT("The real hearing sense rejects a report outside the configured range"),
        Controller->ResolveUnrealCombatTarget(7000));

    Occluder->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Target->SetActorLocation(FirstSight);
    Advance();
    TestTrue(TEXT("Removing the real occluder allows sight reacquisition"), Controller->HasUnrealLineOfSightTo(Target));
    Player->UnPossess();
    TestFalse(TEXT("Live loss of player control immediately rejects the engine sight cache"),
        Controller->HasUnrealLineOfSightTo(Target));
    TestNull(TEXT("An unpossessed target cannot be selected from retained engine observations"),
        Controller->ResolveUnrealCombatTarget(5000));
    return !HasAnyErrors();
}
#endif
