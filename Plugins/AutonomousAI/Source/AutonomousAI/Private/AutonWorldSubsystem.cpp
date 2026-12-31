#include "AutonWorldSubsystem.h"
#include "AutonAgentComponent.h"
#include "AutonAssets.h"
#include "AutonMass.h"
#include "AutonTags.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "MassEntitySubsystem.h"
#include "MassExecutor.h"
#include "MassProcessingContext.h"
#include "NavigationSystem.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogAuton, Log, All);

void UAutonWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Collection.InitializeDependency<UMassEntitySubsystem>();
	Super::Initialize(Collection);
	const UAutonSettings* Settings = GetDefault<UAutonSettings>();
	Simulation.Settings = Settings->Simulation;
	ConfiguredThinks = Settings->Simulation.MaxThinksPerStep;
	if (const UAutonDomainAsset* Asset = Settings->Domain.LoadSynchronous())
	{
		TArray<FString> Errors;
		if (const TSharedPtr<const FAutonDomain> Domain = FAutonDomain::Build(Asset->Domain, Errors)) { Simulation.SetDomain(Domain.ToSharedRef()); }
		else { UE_LOG(LogAuton, Error, TEXT("%s is invalid, using the built-in domain: %s"), *Asset->GetName(), *FString::Join(Errors, TEXT("; "))); }
	}
	Simulation.OnEmbodiedAttack = [this](const FAutonId Attacker, const FAutonId Victim, const float Amount)
	{
		AActor* Target = FindActor(Victim);
		const UAutonAgentComponent* Component = Target ? Target->FindComponentByClass<UAutonAgentComponent>() : nullptr;
		if (!Component) { return; }
		// The attacker may have no Actor, so remember who it was for ResolveAttacker.
		const TGuardValue<int64> Guard(PendingAttacker, Attacker);
		const APawn* Pawn = Cast<APawn>(FindActor(Attacker));
		UGameplayStatics::ApplyDamage(Target, Amount * Component->MaxHealth, Pawn ? Pawn->GetController() : nullptr, FindActor(Attacker), nullptr);
	};
}

void UAutonWorldSubsystem::Deinitialize()
{
	// Mass may already be gone. Its entities disappear with it.
	Entities.Reset();
	Bodies.Reset();
	Super::Deinitialize();
}

void UAutonWorldSubsystem::RegisterArchetype(UAutonArchetypeAsset* Archetype) { if (Archetype) { Archetypes.Add(Archetype->GetFName(), Archetype); } }

int64 UAutonWorldSubsystem::AddAgent(UAutonArchetypeAsset* Archetype, const FVector Location, const FString& Name, const int32 Seed)
{
	if (!Archetype || Location.ContainsNaN()) { return 0; }
	RegisterArchetype(Archetype);
	FAutonAgent Agent;
	FAutonMind Mind;
	Archetype->MakeAgent(Seed != 0 ? Seed : static_cast<int32>(GetTypeHash(Simulation.Data.NextId) & 0x7fffffff), Agent, Mind);
	Agent.Name = Name;
	Agent.Hot.Location = Location;
	return Simulation.AddAgent(MoveTemp(Agent), MoveTemp(Mind));
}

void UAutonWorldSubsystem::RegisterActor(const int64 Agent, UAutonAgentComponent* Component)
{
	FBody& Body = Bodies.FindOrAdd(Agent);
	Body.Component = Component;
	ActorIds.Add(Component->GetOwner(), Agent);
	Simulation.SetEmbodied(Agent, true);
}

void UAutonWorldSubsystem::UnregisterActor(const int64 Agent, UAutonAgentComponent* Component)
{
	ActorIds.Remove(Component->GetOwner());
	const FBody* Body = Bodies.Find(Agent);
	if (!Body || Body->Component.Get(true) != Component) { return; }
	Simulation.SetLocation(Agent, Component->GetOwner()->GetActorLocation());
	Simulation.SetEmbodied(Agent, false);
	Bodies.Remove(Agent);
}

AActor* UAutonWorldSubsystem::FindActor(const int64 Agent) const
{
	const FBody* Body = Bodies.Find(Agent);
	const UAutonAgentComponent* Component = Body ? Body->Component.Get() : nullptr;
	return Component ? Component->GetOwner() : nullptr;
}

int64 UAutonWorldSubsystem::FindAgentId(const AActor* Actor) const
{
	const int64* Found = Actor ? ActorIds.Find(Actor) : nullptr;
	return Found ? *Found : 0;
}

int64 UAutonWorldSubsystem::ResolveAttacker(const AActor* Attacker) const { return PendingAttacker != 0 ? PendingAttacker : FindAgentId(Attacker); }

void UAutonWorldSubsystem::ReportDisturbance(const FVector Location, const float Radius, const float Intensity)
{
	SightCache.Invalidate();
	Simulation.Disturb(Location, Radius, Intensity);
}

int32 UAutonWorldSubsystem::AssignGroup(const TArray<int64>& Members, const TArray<FVector>& Locations)
{
	TArray<FAutonObjective> Objectives;
	for (const FVector& Location : Locations) { Objectives.Add({ Location, 1 }); }
	const TArray<int32> Assigned = Simulation.AssignObjectives(Members, Objectives);
	int32 Accepted = 0;
	for (int32 Member = 0; Member < Members.Num(); ++Member)
	{
		if (Assigned[Member] == INDEX_NONE) { continue; }
		// An order is information plus encouragement. A starving member may still refuse.
		FAutonBelief Order;
		Order.Subject = FAutonWorld::FirstEventId + Simulation.Data.NextId++;
		Order.Predicate = AutonTags::Belief_Disturbance;
		Order.Location = Locations[Assigned[Member]];
		Order.Source = EAutonSource::Communicated;
		Order.Time = Simulation.Data.Now;
		if (Simulation.Tell(Members[Member], Order)) { Simulation.ProposeGoal(Members[Member], AutonTags::Goal_Investigate, 0.4f, 300.0f); ++Accepted; }
	}
	return Accepted;
}

bool UAutonWorldSubsystem::LoadSimulation(const TArray<uint8>& Bytes, FString& OutError)
{
	if (!Simulation.Load(Bytes, OutError)) { return false; }
	TArray<int64> Ids;
	Bodies.GetKeys(Ids);
	for (const int64 Id : Ids)
	{
		FBody& Body = Bodies[Id];
		if (Body.bSpawned) { RetireBody(Id); continue; }
		if (Simulation.FindAgent(Id) != INDEX_NONE) { Simulation.SetEmbodied(Id, true); if (Body.Component.IsValid()) { Body.Component->BindAgent(Id); } }
	}
	ReleaseEntities();
	return true;
}

void UAutonWorldSubsystem::Tick(const float DeltaTime)
{
	Super::Tick(DeltaTime);
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_SubsystemTick);
	const UAutonSettings* Settings = GetDefault<UAutonSettings>();
	Accumulated += DeltaTime;
	if (Accumulated < Settings->StepIntervalSeconds) { return; }
	// After a hitch, catch up on simulated time but not on wasted steps.
	double Seconds = FMath::Min(Accumulated, 1.0f) * Settings->TimeScale;
	Accumulated = 0.0f;
	for (auto It = Bodies.CreateIterator(); It; ++It)
	{
		const UAutonAgentComponent* Component = It.Value().Component.Get();
		if (!Component) { Simulation.SetEmbodied(It.Key(), false); It.RemoveCurrent(); continue; }
		Simulation.SetLocation(It.Key(), Component->GetOwner()->GetActorLocation());
	}
	const double Start = FPlatformTime::Seconds();
	while (Seconds > 0.0)
	{
		const double Slice = FMath::Min(Seconds, static_cast<double>(FMath::Max(Simulation.Settings.MaxStepSeconds, 0.1f)));
		Simulation.Step(Slice, Settings->bUseMass && IntegrateWithMass(static_cast<float>(Slice)));
		Seconds -= Slice;
	}
	if (Settings->BudgetMilliseconds > 0.0f)
	{
		const double Spent = (FPlatformTime::Seconds() - Start) * 1000.0;
		int32& Thinks = Simulation.Settings.MaxThinksPerStep;
		if (Spent > Settings->BudgetMilliseconds) { Thinks = FMath::Max(1, Thinks / 2); }
		else if (Spent < 0.5 * Settings->BudgetMilliseconds) { Thinks = FMath::Min(ConfiguredThinks, Thinks + 1 + Thinks / 8); }
	}
	TArray<TWeakObjectPtr<UAutonAgentComponent>, TInlineAllocator<32>> Components;
	for (const auto& Body : Bodies) { Components.Add(Body.Value.Component); }
	for (const TWeakObjectPtr<UAutonAgentComponent>& Component : Components) { if (Component.IsValid()) { Component->UpdateFromSimulation(); } }

	if (GetWorld()->GetTimeSeconds() >= NextDetailUpdate)
	{
		NextDetailUpdate = GetWorld()->GetTimeSeconds() + 0.5;
		UpdateDetail();
	}
}

bool UAutonWorldSubsystem::IntegrateWithMass(const float Seconds)
{
	UMassEntitySubsystem* Mass = GetWorld()->GetSubsystem<UMassEntitySubsystem>();
	if (!Mass) { return false; }
	FMassEntityManager& Manager = Mass->GetMutableEntityManager();
	// Structural changes are impossible while another system is iterating.
	if (Manager.IsProcessing()) { return false; }
	TArray<FAutonAgent>& Agents = Simulation.Data.Agents;
	if (Entities.Num() < Agents.Num())
	{
		const FMassArchetypeHandle Archetype = Manager.CreateArchetype({ FAutonHotFragment::StaticStruct() });
		Manager.BatchCreateEntities(Archetype, Agents.Num() - Entities.Num(), Entities);
	}
	while (Entities.Num() > Agents.Num()) { Manager.DestroyEntity(Entities.Pop()); }
	if (Agents.IsEmpty()) { return false; }
	if (!Processor)
	{
		Processor = NewObject<UAutonIntegrateProcessor>(this);
		Processor->CallInitialize(this, Manager.AsShared());
	}
	for (int32 Index = 0; Index < Agents.Num(); ++Index)
	{
		FAutonHotFragment& Fragment = Manager.GetFragmentDataChecked<FAutonHotFragment>(Entities[Index]);
		Fragment.AgentId = Agents[Index].Id;
		Fragment.Hot = Agents[Index].Hot;
	}
	UE::Mass::FProcessingContext Context(Manager, Seconds);
	UE::Mass::Executor::Run(*Processor, Context);
	for (int32 Index = 0; Index < Agents.Num(); ++Index) { Agents[Index].Hot = Manager.GetFragmentDataChecked<FAutonHotFragment>(Entities[Index]).Hot; }
	return true;
}

void UAutonWorldSubsystem::ReleaseEntities()
{
	UMassEntitySubsystem* Mass = GetWorld() ? GetWorld()->GetSubsystem<UMassEntitySubsystem>() : nullptr;
	if (Mass)
	{
		FMassEntityManager& Manager = Mass->GetMutableEntityManager();
		for (const FMassEntityHandle Entity : Entities) { if (Manager.IsEntityValid(Entity)) { Manager.DestroyEntity(Entity); } }
	}
	Entities.Reset();
}

bool UAutonWorldSubsystem::IsGroundReady(const FVector& Location) const
{
	const UWorldPartitionSubsystem* Partition = GetWorld()->GetSubsystem<UWorldPartitionSubsystem>();
	if (!GetWorld()->IsPartitionedWorld() || !Partition) { return true; }
	FWorldPartitionStreamingQuerySource Source(Location);
	Source.bUseGridLoadingRange = false;
	Source.Radius = 500.0f;
	return Partition->IsStreamingCompleted(EWorldPartitionRuntimeCellState::Activated, { Source }, false);
}

void UAutonWorldSubsystem::UpdateDetail()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_UpdateDetail);
	const UAutonSettings* Settings = GetDefault<UAutonSettings>();
	TArray<FVector, TInlineAllocator<4>> Viewers;
	TArray<int64, TInlineAllocator<4>> ViewerIds;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const APawn* Pawn = It->IsValid() ? (*It)->GetPawn() : nullptr;
		if (!Pawn) { continue; }
		Viewers.Add(Pawn->GetActorLocation());
		if (const int64 Id = FindAgentId(Pawn)) { ViewerIds.Add(Id); }
	}
	if (Viewers.IsEmpty()) { return; }
	struct FCandidate { double Distance; int32 Index; };
	TArray<FCandidate> Candidates;
	TArray<int64> Retire;
	for (int32 Index = 0; Index < Simulation.Data.Agents.Num(); ++Index)
	{
		const FAutonAgent& Agent = Simulation.Data.Agents[Index];
		double Distance = MAX_dbl;
		for (const FVector& Viewer : Viewers) { Distance = FMath::Min(Distance, FVector::Dist(Viewer, Agent.Hot.Location)); }
		// Somebody with a history with the player stays interesting further away.
		double Relevance = 1.0;
		for (const int64 Viewer : ViewerIds)
		{
			if (Simulation.Data.Minds[Index].Target == Viewer) { Relevance = 2.0; }
			else if (const FAutonRelationship* Relation = Simulation.Data.Minds[Index].FindRelationship(Viewer)) { Relevance = FMath::Max(Relevance, 1.0 + 0.5 * FMath::Abs(Relation->Affinity)); }
		}
		const double Effective = Distance / Relevance;
		// Leaving a level of detail takes 20% more distance than entering it.
		auto Limit = [&Agent](const float Radius, const EAutonLod Lod) { return Radius * (Agent.Lod <= Lod ? 1.2 : 1.0); };
		const EAutonLod Lod = Effective < Limit(Settings->FullRadius, EAutonLod::Full) ? EAutonLod::Full
			: Effective < Limit(Settings->NearRadius, EAutonLod::Near) ? EAutonLod::Near
			: Effective < Limit(Settings->RegionalRadius, EAutonLod::Regional) ? EAutonLod::Regional : EAutonLod::Dormant;
		Simulation.SetLod(Agent.Id, Lod);
		const FBody* Body = Bodies.Find(Agent.Id);
		if (Lod == EAutonLod::Full && !Body && Agent.Hot.Body.IsAlive() && Archetypes.Contains(Agent.Archetype)) { Candidates.Add({ Effective, Index }); }
		else if (Lod != EAutonLod::Full && Body && Body->bSpawned)
		{
			// Never vanish in plain view.
			const AActor* Actor = FindActor(Agent.Id);
			if (!Actor || !Actor->WasRecentlyRendered(1.0f)) { Retire.Add(Agent.Id); }
		}
	}
	for (const int64 Id : Retire) { RetireBody(Id); }
	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Distance != B.Distance ? A.Distance < B.Distance : A.Index < B.Index; });
	int32 Spawned = 0;
	for (const auto& Body : Bodies) { Spawned += Body.Value.bSpawned ? 1 : 0; }
	// A few per update, so that entering a town does not cause a hitch.
	for (int32 Slot = 0; Slot < FMath::Min(Candidates.Num(), 3) && Spawned < Settings->MaxActors; ++Slot, ++Spawned) { SpawnBody(Candidates[Slot].Index); }
}

void UAutonWorldSubsystem::SpawnBody(const int32 Index)
{
	const FAutonAgent Agent = Simulation.Data.Agents[Index];
	const UAutonArchetypeAsset* Archetype = Archetypes[Agent.Archetype];
	UClass* PawnClass = Archetype->PawnClass.LoadSynchronous();
	if (!PawnClass || !IsGroundReady(Agent.Hot.Location)) { return; }
	const float HalfHeight = PawnClass->GetDefaultObject<APawn>()->GetDefaultHalfHeight();
	FVector Location = Agent.Hot.Location;
	FHitResult Ground;
	FNavLocation OnNav;
	// Only static ground counts, not somebody's head. Look from the agent's own height
	// first: a search from high above would find the roof of a tunnel, not its floor.
	auto FindGround = [&](const double Above)
	{
		return GetWorld()->LineTraceSingleByObjectType(Ground, Location + FVector(0, 0, Above), Location - FVector(0, 0, 5000), FCollisionObjectQueryParams(ECC_WorldStatic)) && !Ground.bStartPenetrating;
	};
	const UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (Navigation && Navigation->ProjectPointToNavigation(Location, OnNav, FVector(500.0, 500.0, 2000.0))) { Location = OnNav.Location; }
	else if (FindGround(50.0) || FindGround(2000.0)) { Location = Ground.ImpactPoint; }
	else { return; } // No ground here yet; stay abstract and try again.
	Location.Z += HalfHeight;
	const FVector Heading = Agent.Hot.Destination - Agent.Hot.Location;
	const FTransform Transform(FRotator(0.0, Heading.IsNearlyZero() ? 0.0 : Heading.Rotation().Yaw, 0.0), Location);
	APawn* Pawn = GetWorld()->SpawnActorDeferred<APawn>(PawnClass, Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding);
	if (!Pawn) { return; }
	UAutonAgentComponent* Component = Pawn->FindComponentByClass<UAutonAgentComponent>();
	if (!Component)
	{
		Component = NewObject<UAutonAgentComponent>(Pawn);
		Pawn->AddInstanceComponent(Component);
	}
	Component->BindAgent(Agent.Id);
	Pawn->AutoPossessAI = EAutoPossessAI::Spawned;
	Bodies.FindOrAdd(Agent.Id).bSpawned = true;
	Pawn->FinishSpawning(Transform);
	if (!IsValid(Pawn)) { Bodies.Remove(Agent.Id); return; }
	if (!Component->IsRegistered()) { Component->RegisterComponent(); }
	if (!Pawn->GetController()) { Pawn->SpawnDefaultController(); }
}

void UAutonWorldSubsystem::RetireBody(const int64 Agent)
{
	AActor* Actor = FindActor(Agent);
	if (Actor) { Actor->Destroy(); } // EndPlay hands position and plan back.
	else { Bodies.Remove(Agent); Simulation.SetEmbodied(Agent, false); }
}
