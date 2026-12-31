#include "AIController.h"
#include "AutonActors.h"
#include "AutonAgentComponent.h"
#include "AutonAssets.h"
#include "AutonScenarios.h"
#include "AutonStateTree.h"
#include "AutonTags.h"
#include "AutonTestTypes.h"
#include "AutonWorldSubsystem.h"
#include "Components/StateTreeAIComponentSchema.h"
#include "Components/StateTreeComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "SmartObjectComponent.h"
#include "SmartObjectSubsystem.h"
#include "StateTree.h"
#include "StateTreeCompiler.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace AutonTags;

#define AUTON_TEST(Class, Name) IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "AutonomousAI." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// A real game world with physics-free characters.
	struct FTestWorld
	{
		UGameInstance* Instance;
		UWorld* World;
		UAutonWorldSubsystem* Subsystem;
		FTestWorld()
		{
			// With a game mode: without one Actors do not begin play and pawns ignore damage.
			Instance = NewObject<UGameInstance>(GEngine);
			Instance->AddToRoot();
			Instance->InitializeStandalone(TEXT("AutonTest"));
			World = Instance->GetWorld();
			World->SetGameMode(FURL());
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			Subsystem = World->GetSubsystem<UAutonWorldSubsystem>();
		}
		~FTestWorld()
		{
			World->BeginTearingDown();
			World->EndPlay(EEndPlayReason::Quit);
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
			Instance->Shutdown();
			Instance->RemoveFromRoot();
		}
		void Tick(const int32 Frames) { for (int32 Frame = 0; Frame < Frames; ++Frame) { World->Tick(LEVELTICK_All, 0.1f); ++GFrameCounter; } }
		AAutonDemoCharacter* Spawn(const FVector& Location)
		{
			FActorSpawnParameters Parameters;
			Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			AAutonDemoCharacter* Character = World->SpawnActor<AAutonDemoCharacter>(Location, FRotator::ZeroRotator, Parameters);
			Character->GetCharacterMovement()->GravityScale = 0.0f;
			return Character;
		}
		FAutonMind& Mind(const UAutonAgentComponent* Component) { FAutonWorld& Sim = Subsystem->GetSimulation(); return Sim.Data.Minds[Sim.FindAgent(Component->GetAgentId())]; }
		FAutonAgent& Agent(const UAutonAgentComponent* Component) { FAutonWorld& Sim = Subsystem->GetSimulation(); return Sim.Data.Agents[Sim.FindAgent(Component->GetAgentId())]; }
	};
}

AUTON_TEST(FAutonMassTest, "Engine.MassMatchesPlainLoop")
bool FAutonMassTest::RunTest(const FString&)
{
	FTestWorld Test;
	if (!TestNotNull(TEXT("Subsystem exists"), Test.Subsystem)) { return false; }
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	FAutonWorld Reference;
	Reference.Settings = Sim.Settings;
	AutonScenarios::BuildSettlement(Sim, 200, 4);
	AutonScenarios::BuildSettlement(Reference, 200, 4);
	const UAutonSettings* Settings = GetDefault<UAutonSettings>();
	for (int32 Frame = 0; Frame < 300; ++Frame)
	{
		Test.Tick(1);
	}
	TestEqual(TEXT("One entity per agent"), Test.Subsystem->GetMassEntityCount(), Settings->bUseMass ? 200 : 0);
	// Frame accumulation decides the number of steps, so replay the elapsed time.
	const double Elapsed = Sim.Data.Now - Reference.Data.Now;
	TestTrue(TEXT("The simulation ran"), Elapsed > 10.0);
	FAutonHot Plain = Reference.Data.Agents[0].Hot;
	Plain.Integrate(Elapsed);
	TestTrue(TEXT("Needs grow at the same rate"), FMath::IsNearlyEqual(Plain.Needs.Fatigue, Sim.Data.Agents[0].Hot.Needs.Fatigue, 0.001f));
	Sim.RemoveAgent(Sim.Data.Agents[0].Id);
	Test.Tick(3);
	TestEqual(TEXT("Entities follow removal"), Test.Subsystem->GetMassEntityCount(), Settings->bUseMass ? 199 : 0);
	return true;
}

AUTON_TEST(FAutonEmbodiedTest, "Engine.ActorCarriesOutPlan")
bool FAutonEmbodiedTest::RunTest(const FString&)
{
	FTestWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	FAutonSite Well;
	Well.Offers.AddTag(Site_Water);
	Well.Stock.AddDefaulted_GetRef().Item = Inv_Water;
	Well.Stock[0].Amount = 5.0f;
	const FAutonId WellId = Sim.AddSite(Well);
	const AAutonDemoCharacter* Character = Test.Spawn(FVector(20, 0, 0));
	UAutonAgentComponent* Component = Character->FindComponentByClass<UAutonAgentComponent>();
	Test.Agent(Component).Hot.Needs.Thirst = 0.95f;
	Sim.Wake(Component->GetAgentId());
	bool bActed = false;
	for (int32 Frame = 0; Frame < 800 && Test.Agent(Component).Hot.Needs.Thirst > 0.5f; ++Frame) { Test.Tick(1); bActed |= Component->GetAction() == Action_Drink && Component->GetPhase() == EAutonPhase::Acting; }
	TestTrue(TEXT("Performed the action at the well"), bActed);
	TestTrue(TEXT("Thirst is quenched"), Test.Agent(Component).Hot.Needs.Thirst < 0.1f);
	TestEqual(TEXT("Water was used up"), Sim.FindSite(WellId)->GetStock(Inv_Water), 4.0f);

	// No navigation leads to a distant well: the agent must notice, not stand still.
	FAutonSite Far = Well;
	Far.Location = FVector(9000, 0, 0);
	const FAutonId FarId = Sim.AddSite(Far);
	Sim.SetSiteUsable(WellId, false);
	FAutonBelief Belief;
	Belief.Subject = FarId; Belief.Predicate = Site_Water; Belief.Location = Far.Location; Belief.Time = Sim.Data.Now;
	Sim.Tell(Component->GetAgentId(), Belief);
	Test.Mind(Component).Knowledge.Forget(WellId, Site_Water);
	Test.Agent(Component).Hot.Needs.Thirst = 0.95f;
	Sim.Wake(Component->GetAgentId(), true);
	Test.Tick(30);
	const FAutonBelief* Blocked = Test.Mind(Component).Knowledge.Find(FarId, Belief_Blocked);
	TestTrue(TEXT("Remembers that the way is blocked"), Blocked && Blocked->Source == EAutonSource::Inferred);
	return true;
}

namespace
{
	// The same world with solid ground, walls and a navigation mesh built from them.
	struct FNavWorld : FTestWorld
	{
		ERuntimeGenerationType* Generation;
		ERuntimeGenerationType OldGeneration;
		UNavigationSystemV1* Navigation = nullptr;
		FNavWorld()
		{
			// Project settings normally decide this. The class default is put back afterwards.
			const FProperty* Property = ANavigationData::StaticClass()->FindPropertyByName(TEXT("RuntimeGeneration"));
			Generation = Property->ContainerPtrToValuePtr<ERuntimeGenerationType>(GetMutableDefault<ARecastNavMesh>());
			OldGeneration = *Generation;
			*Generation = ERuntimeGenerationType::Dynamic;
			AddBlock(FVector(0, 0, -50), FVector(8000, 8000, 100));
		}
		~FNavWorld() { *Generation = OldGeneration; }
		AStaticMeshActor* AddBlock(const FVector& Center, const FVector& Size)
		{
			AStaticMeshActor* Block = World->SpawnActor<AStaticMeshActor>(Center, FRotator::ZeroRotator);
			Block->SetMobility(EComponentMobility::Movable);
			Block->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
			Block->SetActorScale3D(Size / 100.0);
			return Block;
		}
		bool BuildNavigation()
		{
			FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode, nullptr, false);
			Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
			if (!Navigation) { return false; }
			Navigation->bWholeWorldNavigable = true;
			Navigation->InitializeForWorld(*World, FNavigationSystemRunMode::GameMode);
			Navigation->Build();
			FNavLocation Found;
			return Navigation->ProjectPointToNavigation(FVector(0, 0, 0), Found, FVector(100));
		}
		UAutonAgentComponent* SpawnWalker(const FVector& Location)
		{
			AAutonDemoCharacter* Character = Spawn(Location);
			Character->GetCharacterMovement()->GravityScale = 1.0f;
			return Character->FindComponentByClass<UAutonAgentComponent>();
		}
		FAutonId AddWell(const FVector& Location)
		{
			FAutonSite Well;
			Well.Offers.AddTag(Site_Water);
			Well.Location = Location;
			Well.Stock.AddDefaulted_GetRef().Item = Inv_Water;
			Well.Stock[0].Amount = 5.0f;
			return Subsystem->GetSimulation().AddSite(Well);
		}
		void Inform(const UAutonAgentComponent* Component, const FAutonId Site, const FGameplayTag Offer)
		{
			FAutonWorld& Sim = Subsystem->GetSimulation();
			FAutonBelief Belief;
			Belief.Subject = Site; Belief.Predicate = Offer; Belief.Location = Sim.FindSite(Site)->Location; Belief.Time = Sim.Data.Now;
			Sim.Tell(Component->GetAgentId(), Belief);
		}
	};
}

AUTON_TEST(FAutonNavWalkTest, "Engine.WalksAroundWalls")
bool FAutonNavWalkTest::RunTest(const FString&)
{
	FNavWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	Test.AddBlock(FVector(1000, 0, 200), FVector(100, 2000, 400));
	if (!TestTrue(TEXT("Navigation mesh is built"), Test.BuildNavigation())) { return false; }
	const FAutonId Well = Test.AddWell(FVector(2000, 0, 0));
	const UAutonAgentComponent* Component = Test.SpawnWalker(FVector(0, 0, 100));
	Test.Inform(Component, Well, Site_Water);
	Test.Agent(Component).Hot.Needs.Thirst = 0.95f;
	Sim.Wake(Component->GetAgentId(), true);
	double Sideways = 0.0, DrinkDistance = MAX_dbl;
	for (int32 Frame = 0; Frame < 1500 && Test.Agent(Component).Hot.Needs.Thirst > 0.5f; ++Frame)
	{
		Test.Tick(1);
		const FVector Location = Component->GetOwner()->GetActorLocation();
		if (FMath::Abs(Location.X - 1000.0) < 50.0) { Sideways = FMath::Max(Sideways, FMath::Abs(Location.Y)); }
		if (Component->GetPhase() == EAutonPhase::Acting && Component->GetAction() == Action_Drink) { DrinkDistance = FMath::Min(DrinkDistance, FVector::Dist2D(Location, FVector(2000, 0, 0))); }
	}
	AddInfo(FString::Printf(TEXT("passed the wall %.0f cm from its middle, drank %.0f cm from the well"), Sideways, DrinkDistance));
	TestTrue(TEXT("Went round the end of the wall"), Sideways > 1000.0);
	TestTrue(TEXT("Drank at the well"), DrinkDistance < 200.0);
	TestTrue(TEXT("Thirst is quenched"), Test.Agent(Component).Hot.Needs.Thirst < 0.1f);
	return true;
}

AUTON_TEST(FAutonNavSealedTest, "Engine.GivesUpOnSealedPlace")
bool FAutonNavSealedTest::RunTest(const FString&)
{
	FNavWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	for (const double Side : { -500.0, 500.0 })
	{
		Test.AddBlock(FVector(1500 + Side, 0, 200), FVector(100, 1100, 400));
		Test.AddBlock(FVector(1500, Side, 200), FVector(1100, 100, 400));
	}
	if (!TestTrue(TEXT("Navigation mesh is built"), Test.BuildNavigation())) { return false; }
	const FAutonId Sealed = Test.AddWell(FVector(1500, 0, 0));
	const FAutonId Open = Test.AddWell(FVector(-3000, 0, 0));
	const UAutonAgentComponent* Component = Test.SpawnWalker(FVector(0, 0, 100));
	Test.Inform(Component, Sealed, Site_Water);
	Test.Inform(Component, Open, Site_Water);
	Test.Agent(Component).Hot.Needs.Thirst = 0.95f;
	Sim.Wake(Component->GetAgentId(), true);
	for (int32 Frame = 0; Frame < 2000 && Test.Agent(Component).Hot.Needs.Thirst > 0.5f; ++Frame) { Test.Tick(1); }
	TestNotNull(TEXT("Remembers the nearer well as unreachable"), Test.Mind(Component).Knowledge.Find(Sealed, Belief_Blocked));
	TestTrue(TEXT("Thirst is quenched elsewhere"), Test.Agent(Component).Hot.Needs.Thirst < 0.1f);
	TestEqual(TEXT("The sealed well is untouched"), Sim.FindSite(Sealed)->GetStock(Inv_Water), 5.0f);
	TestEqual(TEXT("The open well was used"), Sim.FindSite(Open)->GetStock(Inv_Water), 4.0f);
	return true;
}

AUTON_TEST(FAutonNavChangeTest, "Engine.CopesWithNewObstacle")
bool FAutonNavChangeTest::RunTest(const FString&)
{
	FNavWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	if (!TestTrue(TEXT("Navigation mesh is built"), Test.BuildNavigation())) { return false; }
	const FAutonId Well = Test.AddWell(FVector(3000, 0, 0));
	const UAutonAgentComponent* Component = Test.SpawnWalker(FVector(0, 0, 100));
	Test.Inform(Component, Well, Site_Water);
	Test.Agent(Component).Hot.Needs.Thirst = 0.95f;
	Sim.Wake(Component->GetAgentId(), true);
	Test.Tick(20);
	const double Before = Component->GetOwner()->GetActorLocation().X;
	TestTrue(TEXT("Is on the way when the wall comes down"), Before > 100.0 && Before < 1200.0);
	Test.AddBlock(FVector(1800, 0, 200), FVector(100, 2000, 400));
	double Sideways = 0.0;
	for (int32 Frame = 0; Frame < 2500 && Test.Agent(Component).Hot.Needs.Thirst > 0.5f; ++Frame)
	{
		Test.Tick(1);
		// The mesh is rebuilt on worker threads in real time, while this loop runs far faster.
		if (Frame < 100) { FPlatformProcess::Sleep(0.005f); }
		const FVector Location = Component->GetOwner()->GetActorLocation();
		if (FMath::Abs(Location.X - 1800.0) < 50.0) { Sideways = FMath::Max(Sideways, FMath::Abs(Location.Y)); }
	}
	TestTrue(TEXT("Went round the new wall"), Sideways > 1000.0);
	TestTrue(TEXT("Still got there"), Test.Agent(Component).Hot.Needs.Thirst < 0.1f);
	return true;
}

AUTON_TEST(FAutonSmartObjectTest, "Engine.SmartObjectSlots")
bool FAutonSmartObjectTest::RunTest(const FString&)
{
	FNavWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	if (!TestTrue(TEXT("Navigation mesh is built"), Test.BuildNavigation())) { return false; }
	USmartObjectSubsystem* Objects = USmartObjectSubsystem::GetCurrent(Test.World);
	if (!TestNotNull(TEXT("Smart Object subsystem"), Objects)) { return false; }

	// One bunk with two beds, four metres apart.
	const FVector Bunk(2000, 0, 0);
	const FVector Beds[2] = { Bunk + FVector(0, -200, 0), Bunk + FVector(0, 200, 0) };
	AActor* Furniture = Test.World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Furniture);
	Furniture->SetRootComponent(Root);
	Root->RegisterComponent();
	Furniture->SetActorLocation(Bunk);
	USmartObjectDefinition* Definition = NewObject<USmartObjectDefinition>(Furniture);
	for (const FVector& Bed : Beds)
	{
		FSmartObjectSlotDefinition& Slot = Definition->DebugAddSlot();
		Slot.Offset = FVector3f(Bed - Bunk);
		Slot.BehaviorDefinitions.Add(NewObject<UAutonTestSlotBehavior>(Definition));
	}
	USmartObjectComponent* Component = NewObject<USmartObjectComponent>(Furniture);
	Component->SetupAttachment(Root);
	Component->SetDefinition(Definition);
	Component->RegisterComponent();
	const FSmartObjectHandle Handle = Component->GetRegisteredHandle();
	if (!TestTrue(TEXT("The bunk is registered"), Handle.IsValid())) { return false; }
	TArray<FSmartObjectSlotHandle> Slots;
	Objects->GetAllSlots(Handle, Slots);
	if (!TestEqual(TEXT("Two slots"), Slots.Num(), 2)) { return false; }
	auto Claimed = [&] { int32 Count = 0; for (const FSmartObjectSlotHandle& Slot : Slots) { Count += Objects->GetSlotState(Slot) == ESmartObjectSlotState::Claimed ? 1 : 0; } return Count; };
	TestEqual(TEXT("Both start free"), Claimed(), 0);

	FAutonSite Place;
	Place.Offers.AddTag(Site_Rest);
	Place.Location = Bunk;
	const FAutonId Site = Sim.AddSite(Place);
	TArray<UAutonAgentComponent*> People;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		People.Add(Test.SpawnWalker(FVector(-300.0 * Index, 0, 100)));
		Test.Inform(People[Index], Site, Site_Rest);
		FAutonNeeds& Needs = Test.Agent(People[Index]).Hot.Needs;
		Needs.Hunger = Needs.Thirst = Needs.Social = 0.0f;
		Needs.Fatigue = 0.95f;
		Sim.Wake(People[Index]->GetAgentId(), true);
	}
	Test.Tick(300);
	TestEqual(TEXT("Both beds are taken"), Claimed(), 2);
	int32 InBed[2] = { 0, 0 };
	int32 Sleeping = 0;
	UAutonAgentComponent* Sleepers[2] = { nullptr, nullptr };
	UAutonAgentComponent* Left = nullptr;
	for (UAutonAgentComponent* Person : People)
	{
		AddInfo(FString::Printf(TEXT("%s at %s, %s, phase %d"), *Person->GetOwner()->GetName(), *Person->GetOwner()->GetActorLocation().ToCompactString(), *Person->GetAction().ToString(), static_cast<int32>(Person->GetPhase())));
		if (Person->GetAction() != Action_Sleep || Person->GetPhase() != EAutonPhase::Acting) { Left = Person; continue; }
		++Sleeping;
		for (int32 Bed = 0; Bed < 2; ++Bed) { if (FVector::Dist2D(Person->GetOwner()->GetActorLocation(), Beds[Bed]) < 150.0) { ++InBed[Bed]; Sleepers[Bed] = Person; } }
	}
	TestEqual(TEXT("Only two sleep there"), Sleeping, 2);
	TestTrue(TEXT("One in each bed"), InBed[0] == 1 && InBed[1] == 1);
	if (!Left || !Sleepers[0] || !Sleepers[1]) { return false; }
	TestTrue(TEXT("The third rests some other way"), Left->GetAction() == Action_Nap);

	Test.Agent(Sleepers[0]).Hot.Needs.Fatigue = 0.0f;
	Sim.Wake(Sleepers[0]->GetAgentId(), true);
	Test.Tick(5);
	TestEqual(TEXT("Getting up frees the bed"), Claimed(), 1);
	Sleepers[1]->GetOwner()->Destroy();
	TestEqual(TEXT("So does disappearing"), Claimed(), 0);

	Test.Mind(Left).Knowledge.Forget(Site, Belief_Blocked);
	Sim.Wake(Left->GetAgentId(), true);
	Test.Tick(200);
	TestEqual(TEXT("The third can use a free bed later"), Left->GetAction(), FGameplayTag(Action_Sleep));
	TestEqual(TEXT("And claims it"), Claimed(), 1);
	return true;
}

AUTON_TEST(FAutonDamageTest, "Engine.DamageReachesMindAndMovement")
bool FAutonDamageTest::RunTest(const FString&)
{
	FTestWorld Test;
	AAutonDemoCharacter* Victim = Test.Spawn(FVector::ZeroVector);
	AAutonDemoCharacter* Attacker = Test.Spawn(FVector(300, 0, 0));
	const UAutonAgentComponent* Component = Victim->FindComponentByClass<UAutonAgentComponent>();
	const int64 AttackerId = Attacker->FindComponentByClass<UAutonAgentComponent>()->GetAgentId();
	const float Speed = Victim->GetCharacterMovement()->MaxWalkSpeed;
	UGameplayStatics::ApplyDamage(Victim, 60.0f, Attacker->GetController(), Attacker, nullptr);
	TestTrue(TEXT("Health falls"), FMath::IsNearlyEqual(Test.Agent(Component).Hot.Body.Health, 0.4f, 0.01f));
	TestTrue(TEXT("Movement slows"), Victim->GetCharacterMovement()->MaxWalkSpeed < Speed);
	TestEqual(TEXT("Gait changes"), Component->GetGait(), EAutonGait::Limping);
	TestNotNull(TEXT("The attacker is known"), Test.Mind(Component).Knowledge.Find(AttackerId, Belief_Hostile));
	TestTrue(TEXT("It hurts"), Test.Mind(Component).Emotion.Fear > 0.2f);
	UGameplayStatics::ApplyDamage(Victim, 100.0f, Attacker->GetController(), Attacker, nullptr);
	Test.Tick(5);
	TestEqual(TEXT("Dead"), Component->GetGait(), EAutonGait::Incapacitated);
	TestFalse(TEXT("The dead make no plans"), Component->GetGoal().IsValid());
	return true;
}

AUTON_TEST(FAutonSpawnTest, "Engine.BodiesAppearAndRetire")
bool FAutonSpawnTest::RunTest(const FString&)
{
	FTestWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	// A floor and, as in a mine, a roof.
	for (const double Height : { -50.0, 1050.0 })
	{
		AActor* Slab = Test.World->SpawnActor<AActor>();
		UBoxComponent* Box = NewObject<UBoxComponent>(Slab);
		Box->SetBoxExtent(FVector(20000, 20000, 50));
		Box->SetCollisionProfileName(TEXT("BlockAll"));
		Slab->SetRootComponent(Box);
		Box->RegisterComponent();
		Slab->SetActorLocation(FVector(0, 0, Height));
	}
	APlayerController* Player = Test.World->SpawnActor<APlayerController>();
	APawn* Viewer = Test.World->SpawnActor<ADefaultPawn>(FVector(0, 0, 500), FRotator::ZeroRotator);
	Player->Possess(Viewer);
	UAutonArchetypeAsset* Archetype = NewObject<UAutonArchetypeAsset>(GetTransientPackage(), TEXT("AutonTestArchetype"));
	Archetype->PawnClass = AAutonDemoCharacter::StaticClass();
	const int64 Id = Test.Subsystem->AddAgent(Archetype, FVector(1000, 0, 0), TEXT("Local"), 7);

	Test.Tick(20);
	const APawn* Body = Cast<APawn>(Test.Subsystem->FindActor(Id));
	if (!TestNotNull(TEXT("Gets a body near the player"), Body)) { return false; }
	TestNotNull(TEXT("The body has a controller"), Body->GetController());
	TestTrue(TEXT("Stands on the floor"), Body->GetActorLocation().Z > 0.0 && Body->GetActorLocation().Z < 200.0);
	TestTrue(TEXT("Embodied"), Sim.Data.Agents[Sim.FindAgent(Id)].Hot.bEmbodied);

	const FVector Last = Body->GetActorLocation();
	Viewer->SetActorLocation(FVector(0, 500000, 500));
	Test.Tick(20);
	TestNull(TEXT("The body goes when the player leaves"), Test.Subsystem->FindActor(Id));
	const FAutonAgent Abstract = Sim.Data.Agents[Sim.FindAgent(Id)];
	TestTrue(TEXT("Lives on in the abstract"), !Abstract.Hot.bEmbodied && Abstract.Hot.Body.IsAlive() && FVector::Dist(Abstract.Hot.Location, Last) < 2000.0);

	TArray<uint8> Bytes;
	FString Error;
	TestTrue(TEXT("Saves"), Test.Subsystem->SaveSimulation(Bytes));
	Viewer->SetActorLocation(Abstract.Hot.Location + FVector(0, 0, 500));
	Test.Tick(20);
	const AActor* Returned = Test.Subsystem->FindActor(Id);
	TestTrue(TEXT("Returns with the player, on the floor"), Returned && Returned->GetActorLocation().Z > 0.0 && Returned->GetActorLocation().Z < 200.0);
	TestTrue(TEXT("Loads over a living body"), Test.Subsystem->LoadSimulation(Bytes, Error));
	Test.Tick(20);
	TestNotNull(TEXT("Has a body again after loading"), Test.Subsystem->FindActor(Id));

	FTestWorld Later;
	Later.Subsystem->RegisterArchetype(Archetype);
	TestTrue(TEXT("Loads in a new session"), Later.Subsystem->LoadSimulation(Bytes, Error));
	TestTrue(TEXT("The agent is there"), Later.Subsystem->GetSimulation().FindAgent(Id) != INDEX_NONE);
	return true;
}

AUTON_TEST(FAutonDetailTest, "Engine.BodyHandover")
bool FAutonDetailTest::RunTest(const FString&)
{
	FTestWorld Test;
	FAutonWorld& Sim = Test.Subsystem->GetSimulation();
	const FAutonId Id = AutonScenarios::AddPerson(Sim, TEXT("Traveller"), FVector::ZeroVector, TEXT("Miners"), 1);
	const int32 Index = Sim.FindAgent(Id);
	Sim.Data.Minds[Index].Goal = Goal_Explore;
	Sim.Data.Minds[Index].Plan = { Action_Explore };
	Sim.Data.Minds[Index].Phase = EAutonPhase::Traveling;
	Sim.Data.Minds[Index].NextThink = MAX_dbl;
	Sim.Data.Agents[Index].Hot.Destination = FVector(5000, 0, 0);
	Sim.Data.Agents[Index].Hot.bTraveling = true;
	Sim.SetEmbodied(Id, true);
	Sim.Step(1.0);
	TestEqual(TEXT("The simulation does not move an actor"), Sim.Data.Agents[Index].Hot.Location, FVector::ZeroVector);
	Sim.SetLocation(Id, FVector(1000, 0, 0));
	Sim.SetEmbodied(Id, false);
	Sim.Step(1.0);
	TestTrue(TEXT("The journey continues from where the actor was"), Sim.Data.Agents[Index].Hot.Location.X > 1000.0 && Sim.Data.Agents[Index].Hot.Location.X < 1500.0);
	TestEqual(TEXT("With the same plan"), Sim.Data.Minds[Index].CurrentAction(), FGameplayTag(Action_Explore));

	AAutonDemoCharacter* Character = Test.Spawn(FVector(0, 500, 0));
	const int64 Placed = Character->FindComponentByClass<UAutonAgentComponent>()->GetAgentId();
	TestEqual(TEXT("Actor is found"), Test.Subsystem->FindActor(Placed), static_cast<AActor*>(Character));
	Character->Destroy();
	TestNull(TEXT("Actor is gone"), Test.Subsystem->FindActor(Placed));
	TestTrue(TEXT("The agent lives on"), Sim.FindAgent(Placed) != INDEX_NONE && !Sim.Data.Agents[Sim.FindAgent(Placed)].Hot.bEmbodied);
	return true;
}

AUTON_TEST(FAutonStateTreeTest, "Engine.StateTreeDrivesPlan")
bool FAutonStateTreeTest::RunTest(const FString&)
{
	FTestWorld Test;
	UStateTree* Tree = NewObject<UStateTree>(Test.World);
	UStateTreeEditorData* Editor = NewObject<UStateTreeEditorData>(Tree);
	Tree->EditorData = Editor;
	Editor->Schema = NewObject<UStateTreeComponentSchema>(Editor);
	UStateTreeState& Root = Editor->AddRootState();
	Root.AddTask<FAutonStepTask>();
	FStateTreeCompilerLog Log;
	FStateTreeCompiler Compiler(Log);
	if (!TestTrue(TEXT("A StateTree with the plan task compiles"), Compiler.Compile(*Tree))) { Log.DumpToLog(LogTemp); return false; }

	FAutonSite Well;
	Well.Offers.AddTag(Site_Water);
	Well.Stock.AddDefaulted_GetRef().Item = Inv_Water;
	Well.Stock[0].Amount = 5.0f;
	Test.Subsystem->AddSite(Well);
	AAutonDemoCharacter* Character = Test.Spawn(FVector(20, 0, 0));
	UStateTreeComponent* Runner = NewObject<UStateTreeComponent>(Character);
	Runner->SetStartLogicAutomatically(false);
	Runner->SetStateTree(Tree);
	Runner->RegisterComponent();
	Runner->StartLogic();
	const UAutonAgentComponent* Component = Character->FindComponentByClass<UAutonAgentComponent>();
	Test.Tick(1);
	TestTrue(TEXT("The StateTree took over"), Component->bExternallyDriven);
	Test.Agent(Component).Hot.Needs.Thirst = 0.95f;
	Test.Subsystem->GetSimulation().Wake(Component->GetAgentId());
	for (int32 Frame = 0; Frame < 800 && Test.Agent(Component).Hot.Needs.Thirst > 0.5f; ++Frame) { Test.Tick(1); }
	TestTrue(TEXT("The plan was carried out"), Test.Agent(Component).Hot.Needs.Thirst < 0.1f);
	Runner->StopLogic(TEXT("Test"));
	TestFalse(TEXT("Control returns"), Component->bExternallyDriven);
	return true;
}
#endif
