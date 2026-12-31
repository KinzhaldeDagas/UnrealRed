#include "AutonWorld.h"
#include "AutonTags.h"
#include "Async/ParallelFor.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

using namespace AutonTags;

TRACE_DECLARE_INT_COUNTER(AutonThinks, TEXT("Auton/Thinks"));
TRACE_DECLARE_INT_COUNTER(AutonDeferred, TEXT("Auton/DeferredThinks"));
TRACE_DECLARE_INT_COUNTER(AutonNodes, TEXT("Auton/PlannerNodes"));

namespace
{
	constexpr double GridCell = 2500.0;
	constexpr int32 MaxObservedAgents = 16;
	FIntPoint ToGrid(const FVector& Location) { return FIntPoint(FMath::FloorToInt32(Location.X / GridCell), FMath::FloorToInt32(Location.Y / GridCell)); }
}

void FAutonHot::Integrate(const double Seconds)
{
	const float Hours = static_cast<float>(Seconds / 3600.0);
	if (!Body.IsAlive()) { bTraveling = false; return; }
	auto Grow = [Hours](float& Need, const float HoursToCritical) { Need = FMath::Clamp(Need + Hours / HoursToCritical, 0.0f, 1.0f); };
	Grow(Needs.Hunger, 16.0f);
	Grow(Needs.Thirst, 10.0f);
	Grow(Needs.Fatigue, 20.0f);
	Grow(Needs.Social, 24.0f);
	float HealthPerHour = -Body.Bleeding;
	if (Needs.Thirst >= 1.0f) { HealthPerHour -= 0.03f; }
	if (Needs.Hunger >= 1.0f) { HealthPerHour -= 0.01f; }
	if (Needs.Hunger < 0.8f && Needs.Thirst < 0.8f) { HealthPerHour += 0.01f; }
	Body.Health = FMath::Clamp(Body.Health + HealthPerHour * Hours, 0.0f, 1.0f);
	Body.Bleeding *= FMath::Pow(0.5f, Hours * 4.0f);
	Body.Pain *= FMath::Pow(0.5f, Hours * 0.5f);
	if (bTraveling && !bEmbodied)
	{
		Location = FMath::VInterpConstantTo(Location, Destination, static_cast<float>(Seconds), CurrentSpeed());
		if (Location.Equals(Destination, 1.0)) { Location = Destination; bTraveling = false; }
	}
}

float FAutonMind::GetItem(const FGameplayTag Item) const
{
	const FAutonStack* Stack = Inventory.FindByPredicate([&](const FAutonStack& Entry) { return Entry.Item == Item; });
	return Stack ? Stack->Amount : 0.0f;
}

void FAutonMind::AddItem(const FGameplayTag Item, const float Amount)
{
	FAutonStack* Stack = Inventory.FindByPredicate([&](const FAutonStack& Entry) { return Entry.Item == Item; });
	if (!Stack) { Stack = &Inventory.AddDefaulted_GetRef(); Stack->Item = Item; }
	Stack->Amount = FMath::Max(Stack->Amount + Amount, 0.0f);
}

const FAutonRelationship* FAutonMind::FindRelationship(const FAutonId Other) const
{
	return Relationships.FindByPredicate([&](const FAutonRelationship& Entry) { return Entry.Other == Other; });
}

FAutonRelationship& FAutonMind::GetRelationship(const FAutonId Other)
{
	if (const FAutonRelationship* Found = FindRelationship(Other)) { return const_cast<FAutonRelationship&>(*Found); }
	if (Relationships.Num() >= 64)
	{
		// Forget the acquaintance that matters least.
		int32 Least = 0;
		auto Weight = [](const FAutonRelationship& Entry) { return FMath::Abs(Entry.Trust) + FMath::Abs(Entry.Affinity) + Entry.Fear + Entry.Familiarity; };
		for (int32 Index = 1; Index < Relationships.Num(); ++Index) { if (Weight(Relationships[Index]) < Weight(Relationships[Least])) { Least = Index; } }
		Relationships.RemoveAt(Least, EAllowShrinking::No);
	}
	FAutonRelationship& Entry = Relationships.AddDefaulted_GetRef();
	Entry.Other = Other;
	return Entry;
}

FAutonOutcome& FAutonMind::GetOutcome(const FGameplayTag Action)
{
	if (FAutonOutcome* Found = Outcomes.FindByPredicate([&](const FAutonOutcome& Entry) { return Entry.Action == Action; })) { return *Found; }
	FAutonOutcome& Entry = Outcomes.AddDefaulted_GetRef();
	Entry.Action = Action;
	return Entry;
}

void FAutonMind::HoldFact(const FGameplayTag Fact, const float Value, const double Until)
{
	FAutonHeldFact* Found = Facts.FindByPredicate([&](const FAutonHeldFact& Entry) { return Entry.Fact == Fact; });
	if (!Found) { Found = &Facts.AddDefaulted_GetRef(); Found->Fact = Fact; }
	Found->Value = Value;
	Found->Until = Until;
}

float FAutonSite::GetStock(const FGameplayTag Item) const
{
	const FAutonStack* Stack = Stock.FindByPredicate([&](const FAutonStack& Entry) { return Entry.Item == Item; });
	return Stack ? Stack->Amount : 0.0f;
}

void FAutonSite::AddStock(const FGameplayTag Item, const float Amount)
{
	FAutonStack* Stack = Stock.FindByPredicate([&](const FAutonStack& Entry) { return Entry.Item == Item; });
	if (!Stack) { Stack = &Stock.AddDefaulted_GetRef(); Stack->Item = Item; }
	Stack->Amount = FMath::Clamp(Stack->Amount + Amount, 0.0f, Capacity);
}

FAutonWorld::FAutonWorld()
{
	TArray<FString> Errors;
	const TSharedPtr<const FAutonDomain> Default = FAutonDomain::Build(FAutonDomainDef::MakeDefault(), Errors);
	checkf(Default, TEXT("Default domain is invalid: %s"), *FString::Join(Errors, TEXT("; ")));
	SetDomain(Default.ToSharedRef());
	RegisterDefaultActions();
}

void FAutonWorld::SetDomain(TSharedRef<const FAutonDomain> InDomain)
{
	Domain = InDomain;
	TargetPredicates.Reset();
	InventorySymbols.Reset();
	for (const FAutonActionDef& Action : InDomain->GetDef().Actions) { if (Action.TargetPredicate.IsValid()) { TargetPredicates.AddUnique(Action.TargetPredicate); } }
	const FGameplayTag InventoryRoot = FGameplayTag::RequestGameplayTag(TEXT("Auton.Inv"), false);
	for (int32 Index = 0; Index < InDomain->NumSymbols(); ++Index) { if (InDomain->GetSymbolNames()[Index].MatchesTag(InventoryRoot)) { InventorySymbols.Add(Index); } }
	for (int32 Index = 0; Index < Data.Agents.Num(); ++Index) { AbandonPlan(Index); }
}

FAutonId FAutonWorld::AddAgent(FAutonAgent Agent, FAutonMind Mind)
{
	Agent.Id = Data.NextId++;
	Agent.Hot.Body.Sanitize();
	Agent.Hot.Destination = Agent.Hot.Location;
	if (Mind.Seed == 0) { Mind.Seed = static_cast<int32>(HashCombineFast(GetTypeHash(Agent.Id), 0x5bd1e995u) & 0x7fffffff); }
	// Spread first decisions so a large population does not think in one step.
	Mind.NextThink = Data.Now + ThinkInterval(Agent.Lod) * FRandomStream(Mind.Seed).GetFraction();
	Mind.LastThink = Data.Now;
	const FAutonId Id = Agent.Id;
	AgentIndex.Add(Id, Data.Agents.Add(MoveTemp(Agent)));
	Data.Minds.Add(MoveTemp(Mind));
	return Id;
}

void FAutonWorld::RemoveAgent(const FAutonId Id)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE) { return; }
	Data.Agents.RemoveAt(Index);
	Data.Minds.RemoveAt(Index);
	RebuildIndex();
}

FAutonId FAutonWorld::AddSite(FAutonSite Site)
{
	Site.Id = FirstSiteId + Data.NextId++;
	return Data.Sites.Add_GetRef(MoveTemp(Site)).Id;
}

void FAutonWorld::RebuildIndex()
{
	AgentIndex.Reset();
	for (int32 Index = 0; Index < Data.Agents.Num(); ++Index) { AgentIndex.Add(Data.Agents[Index].Id, Index); }
	Grid.Reset();
}

void FAutonWorld::RebuildGrid()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_Grid);
	for (auto& Cell : Grid) { Cell.Value.Reset(); }
	for (int32 Index = 0; Index < Data.Agents.Num(); ++Index) { Grid.FindOrAdd(ToGrid(Data.Agents[Index].Hot.Location)).Add(Index); }
	if (Grid.Num() > 2 * Data.Agents.Num() + 64)
	{
		for (auto It = Grid.CreateIterator(); It; ++It) { if (It.Value().IsEmpty()) { It.RemoveCurrent(); } }
	}
}

void FAutonWorld::ForNeighbours(const FVector& Location, const float Radius, TFunctionRef<bool(int32)> Visit) const
{
	const FIntPoint Low = ToGrid(Location - FVector(Radius));
	const FIntPoint High = ToGrid(Location + FVector(Radius));
	for (int32 X = Low.X; X <= High.X; ++X)
	{
		for (int32 Y = Low.Y; Y <= High.Y; ++Y)
		{
			const TArray<int32>* Cell = Grid.Find(FIntPoint(X, Y));
			if (!Cell) { continue; }
			for (const int32 Index : *Cell)
			{
				if (FVector::DistSquared(Data.Agents[Index].Hot.Location, Location) <= FMath::Square(Radius) && !Visit(Index)) { return; }
			}
		}
	}
}

float FAutonWorld::ThinkInterval(const EAutonLod Lod) const
{
	switch (Lod)
	{
	case EAutonLod::Full: return Settings.ThinkSecondsFull;
	case EAutonLod::Near: return Settings.ThinkSecondsNear;
	case EAutonLod::Regional: return Settings.ThinkSecondsRegional;
	default: return Settings.ThinkSecondsDormant;
	}
}

void FAutonWorld::Advance(double Seconds)
{
	while (Seconds > 0.0)
	{
		const double Slice = FMath::Min(Seconds, static_cast<double>(FMath::Max(Settings.MaxStepSeconds, 0.1f)));
		Step(Slice);
		Seconds -= Slice;
	}
}

void FAutonWorld::Step(const double Seconds, const bool bIntegrated)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_Step);
	LastStep = FAutonStepStats();
	Data.Now += Seconds;
	const EParallelForFlags Flags = Settings.bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread;

	for (int32 Index = 0; Index < Data.Events.Num();)
	{
		if (Data.Events[Index].Time > Data.Now) { ++Index; continue; }
		const FAutonWorldEvent Event = Data.Events[Index];
		Data.Events.RemoveAt(Index);
		RunEvent(Event);
	}
	for (FAutonSite& Site : Data.Sites)
	{
		if (!Site.bUsable) { continue; }
		for (const FAutonStack& Growth : Site.RegrowthPerHour) { Site.AddStock(Growth.Item, Growth.Amount * static_cast<float>(Seconds / 3600.0)); }
	}
	if (!bIntegrated)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Auton_Integrate);
		ParallelFor(TEXT("Auton_Integrate"), Data.Agents.Num(), 256, [&](const int32 Index) { Data.Agents[Index].Hot.Integrate(Seconds); }, Flags);
	}
	RebuildGrid();

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Auton_Actions);
		for (int32 Index = 0; Index < Data.Agents.Num(); ++Index)
		{
			FAutonAgent& Agent = Data.Agents[Index];
			FAutonMind& Mind = Data.Minds[Index];
			if (!Agent.bHasMind) { continue; }
			if (!Agent.Hot.Body.IsAlive()) { if (Mind.NextThink < MAX_dbl) { Die(Index, 0); } continue; }
			if (Mind.Phase == EAutonPhase::Traveling && !Agent.Hot.bEmbodied && !Agent.Hot.bTraveling) { NotifyArrived(Agent.Id, Mind.Revision); }
			else if (Mind.Phase == EAutonPhase::Acting && Data.Now >= Mind.StepDeadline) { FinishStep(Index, Perform(Index)); }
		}
	}

	struct FDue { double Key; int32 Index; };
	TArray<FDue> Due;
	for (int32 Index = 0; Index < Data.Minds.Num(); ++Index)
	{
		if (Data.Minds[Index].NextThink > Data.Now || !Data.Agents[Index].bHasMind) { continue; }
		// Overdue relative to the agent's own interval, so no LOD can starve another.
		const double Interval = FMath::Max(ThinkInterval(Data.Agents[Index].Lod), 0.01f);
		Due.Add({ (Data.Minds[Index].NextThink - Data.Now) / Interval, Index });
	}
	Due.Sort([](const FDue& A, const FDue& B) { return A.Key != B.Key ? A.Key < B.Key : A.Index < B.Index; });
	const int32 Count = FMath::Min(Due.Num(), FMath::Max(Settings.MaxThinksPerStep, 1));
	LastStep.Thinks = Count;
	LastStep.Deferred = Due.Num() - Count;

	TArray<FThought> Thoughts;
	Thoughts.SetNum(Count);
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(Auton_Think);
		// Reads shared state, writes only the thinking agent's own mind.
		ParallelFor(TEXT("Auton_Think"), Count, 4, [&](const int32 Slot) { Think(Due[Slot].Index, Thoughts[Slot]); }, Flags);
	}
	for (int32 Slot = 0; Slot < Count; ++Slot)
	{
		const int32 Index = Due[Slot].Index;
		FAutonMind& Mind = Data.Minds[Index];
		LastStep.Replans += Thoughts[Slot].bReplan ? 1 : 0;
		LastStep.ReusedPlans += Thoughts[Slot].bReused ? 1 : 0;
		LastStep.PlannerNodes += Thoughts[Slot].Nodes;
		if (Mind.bRestartPlan) { Mind.bRestartPlan = false; Mind.Phase = EAutonPhase::Idle; }
		if (Mind.Phase == EAutonPhase::Idle && Mind.Plan.IsValidIndex(Mind.Step)) { StartStep(Index); }
	}
	TRACE_COUNTER_SET(AutonThinks, LastStep.Thinks);
	TRACE_COUNTER_SET(AutonDeferred, LastStep.Deferred);
	TRACE_COUNTER_SET(AutonNodes, LastStep.PlannerNodes);
}

bool FAutonWorld::IsHostile(const int32 Observer, const int32 Other) const
{
	const FAutonAgent& Seen = Data.Agents[Other];
	if (Observer == Other || !Seen.Hot.Body.IsAlive() || Seen.bSurrendered) { return false; }
	if (const FAutonRelationship* Relation = Data.Minds[Observer].FindRelationship(Seen.Id))
	{
		if (Relation->IsHostile()) { return true; }
		if (Relation->Affinity > 0.5f) { return false; }
	}
	return GetStanding(Data.Agents[Observer].Faction, Seen.Faction) < -0.5f;
}

void FAutonWorld::SeeAgentAt(const int32 Observer, const int32 Seen, const float Confidence)
{
	const FAutonAgent& Other = Data.Agents[Seen];
	FAutonKnowledge& Knowledge = Data.Minds[Observer].Knowledge;
	FAutonBelief Belief;
	Belief.Subject = Other.Id;
	Belief.Location = Other.Hot.Location;
	Belief.Confidence = Confidence;
	Belief.Time = Data.Now;
	auto Update = [&](const FGameplayTag Predicate, const bool bTrue, const float Value)
	{
		if (!bTrue) { Knowledge.Forget(Other.Id, Predicate); return; }
		Belief.Predicate = Predicate;
		Belief.Value = Value;
		Knowledge.Learn(Belief, Data.Now, Settings.Memory);
	};
	const bool bAlive = Other.Hot.Body.IsAlive();
	const bool bHostile = IsHostile(Observer, Seen);
	Update(Belief_Hostile, bHostile, Other.bArmed ? 1.0f : 0.4f);
	Update(Belief_Seen, bAlive && !bHostile, 1.0f);
	Update(Belief_Injured, bAlive && !bHostile && Other.Hot.Body.Health < 0.6f, 1.0f - Other.Hot.Body.Health);
}

void FAutonWorld::SeeAgent(const FAutonId Observer, const FAutonId Seen, const float Confidence)
{
	const int32 A = FindAgent(Observer);
	const int32 B = FindAgent(Seen);
	if (A == INDEX_NONE || B == INDEX_NONE || A == B) { return; }
	const bool bKnewThreat = Data.Minds[A].Knowledge.Find(Seen, Belief_Hostile) != nullptr;
	SeeAgentAt(A, B, FMath::Clamp(Confidence, 0.0f, 1.0f));
	if (!bKnewThreat && Data.Minds[A].Knowledge.Find(Seen, Belief_Hostile)) { Wake(Observer); }
}

void FAutonWorld::Observe(const int32 Index)
{
	const FAutonAgent& Agent = Data.Agents[Index];
	FAutonMind& Mind = Data.Minds[Index];
	const float Sight = Settings.SightRadius * FMath::Max(Agent.Hot.Body.Vision, 0.05f);
	for (const FAutonSite& Site : Data.Sites)
	{
		// An embodied agent notices a place only when it is there; its Actor's
		// senses report anything further away.
		const float Range = Agent.Hot.bEmbodied ? Site.Radius : Sight + Site.Radius;
		if (FVector::DistSquared(Site.Location, Agent.Hot.Location) > FMath::Square(Range)) { continue; }
		for (const FGameplayTag Offer : Site.Offers)
		{
			FAutonBelief Belief;
			Belief.Subject = Site.Id;
			Belief.Predicate = Offer;
			Belief.Location = Site.Location;
			Belief.Value = Site.bUsable ? 1.0f : 0.0f;
			Belief.Time = Data.Now;
			Mind.Knowledge.Learn(Belief, Data.Now, Settings.Memory);
		}
	}
	if (Agent.Hot.bEmbodied) { return; }

	TArray<FAutonId, TInlineAllocator<MaxObservedAgents>> Seen;
	ForNeighbours(Agent.Hot.Location, Sight, [&](const int32 Other)
	{
		if (Other == Index) { return true; }
		SeeAgentAt(Index, Other, 1.0f);
		Seen.Add(Data.Agents[Other].Id);
		return Seen.Num() < MaxObservedAgents;
	});
	// Looking where somebody was believed to be and not finding them is evidence too.
	if (Seen.Num() < MaxObservedAgents)
	{
		Mind.Knowledge.Beliefs.RemoveAll([&](const FAutonBelief& Belief)
		{
			return Belief.Subject < FirstSiteId && Belief.Predicate != Belief_Reputation && !Seen.Contains(Belief.Subject)
				&& FVector::DistSquared(Belief.Location, Agent.Hot.Location) < FMath::Square(Sight * 0.8f);
		});
	}
}

const FAutonBelief* FAutonWorld::ChooseTarget(const int32 Index, const FGameplayTag Predicate) const
{
	const FAutonAgent& Agent = Data.Agents[Index];
	const FAutonMind& Mind = Data.Minds[Index];
	const FAutonBelief* Best = nullptr;
	double BestScore = 0.0;
	for (const FAutonBelief& Belief : Mind.Knowledge.Beliefs)
	{
		if (Belief.Predicate != Predicate || Belief.Value <= 0.05f || Belief.Subject == Agent.Id) { continue; }
		const FAutonBelief* Blocked = Mind.Knowledge.Find(Belief.Subject, Belief_Blocked);
		if (Blocked && FAutonKnowledge::Confidence(*Blocked, Data.Now, Settings.Memory) > 0.5f) { continue; }
		const double Distance = FVector::Dist(Belief.Location, Agent.Hot.Location);
		const double Score = FAutonKnowledge::Confidence(Belief, Data.Now, Settings.Memory) * Belief.Value
			* (1.0 - 0.8 * Mind.Memory.DangerAt(Belief.Location, Data.Now)) / (1.0 + Distance / 5000.0);
		if (Score > BestScore) { Best = &Belief; BestScore = Score; }
	}
	return Best;
}

FAutonState FAutonWorld::ProjectState(const int32 Index) const
{
	const FAutonAgent& Agent = Data.Agents[Index];
	const FAutonMind& Mind = Data.Minds[Index];
	const FAutonDomain& D = *Domain;
	FAutonState State = D.MakeState();
	auto Set = [&](const FGameplayTag Tag, const float Value) { D.SetFact(State, Tag, Value); };
	Set(Need_Hunger, Agent.Hot.Needs.Hunger); Set(Need_Thirst, Agent.Hot.Needs.Thirst);
	Set(Need_Fatigue, Agent.Hot.Needs.Fatigue); Set(Need_Social, Agent.Hot.Needs.Social);
	Set(Emotion_Fear, Mind.Emotion.Fear); Set(Emotion_Anger, Mind.Emotion.Anger);
	Set(Emotion_Stress, Mind.Emotion.Stress); Set(Emotion_Joy, Mind.Emotion.Joy);
	Set(Trait_Courage, Mind.Personality.Courage); Set(Trait_Aggression, Mind.Personality.Aggression);
	Set(Trait_Sociability, Mind.Personality.Sociability); Set(Trait_Diligence, Mind.Personality.Diligence);
	Set(Trait_Greed, Mind.Personality.Greed); Set(Trait_Empathy, Mind.Personality.Empathy); Set(Trait_Curiosity, Mind.Personality.Curiosity);
	Set(Self_Health, Agent.Hot.Body.Health); Set(Self_Mobility, Agent.Hot.Body.Mobility);
	Set(Self_Manipulation, Agent.Hot.Body.Manipulation); Set(Self_Pain, Agent.Hot.Body.Pain);
	Set(Self_Armed, Agent.bArmed ? 1.0f : 0.0f); Set(Self_Money, Mind.Money);
	for (const int32 Symbol : InventorySymbols) { State[Symbol] = 0.0f; }
	for (const FAutonStack& Stack : Mind.Inventory) { Set(Stack.Item, Stack.Amount); }
	const float Hour = GetHour();
	for (const FAutonScheduleEntry& Entry : Mind.Schedule)
	{
		const bool bAlready = D.GetFact(State, Entry.Fact) == 1.0f;
		Set(Entry.Fact, bAlready || Entry.Covers(Hour) ? 1.0f : 0.0f);
	}
	for (const FAutonRegion& Region : Data.Regions) { if (Region.Bounds.IsInsideOrOn(Agent.Hot.Location)) { Set(Env_Weather, Region.Weather); break; } }

	// From here on: beliefs, never the authoritative world.
	for (const FGameplayTag Predicate : TargetPredicates)
	{
		if (const FAutonBelief* Belief = ChooseTarget(Index, Predicate)) { Set(Predicate, Belief->Value * FAutonKnowledge::Confidence(*Belief, Data.Now, Settings.Memory)); }
	}
	float Threat = 0.0f;
	bool bInReach = false;
	bool bCompany = false;
	for (const FAutonBelief& Belief : Mind.Knowledge.Beliefs)
	{
		if (Belief.Predicate != Belief_Hostile && Belief.Predicate != Belief_Seen) { continue; }
		const double Distance = FVector::Dist(Belief.Location, Agent.Hot.Location);
		const float Confidence = FAutonKnowledge::Confidence(Belief, Data.Now, Settings.Memory);
		if (Belief.Predicate == Belief_Seen) { bCompany |= Confidence > 0.5f && Distance < Settings.SightRadius; continue; }
		Threat = FMath::Max(Threat, Belief.Value * Confidence * static_cast<float>(FMath::Clamp(1.5 - Distance / Settings.SightRadius, 0.0, 1.0)));
		bInReach |= Confidence > 0.7f && Distance < 2.0 * Settings.ReachRadius;
	}
	Set(Threat_Level, Threat);
	Set(Threat_InReach, bInReach ? 1.0f : 0.0f);
	Set(Social_Company, bCompany ? 1.0f : 0.0f);
	for (const FAutonHeldFact& Fact : Mind.Facts) { if (Fact.Until > Data.Now) { Set(Fact.Fact, Fact.Value); } }
	return State;
}

FAutonActionCosts FAutonWorld::MakeCosts(const int32 Index) const
{
	const FAutonAgent& Agent = Data.Agents[Index];
	const FAutonMind& Mind = Data.Minds[Index];
	FAutonActionCosts Costs;
	for (const FAutonActionDef& Action : Domain->GetDef().Actions)
	{
		if (Agent.Hot.Body.Mobility < Action.MinMobility || Agent.Hot.Body.Manipulation < Action.MinManipulation) { Costs.Add(-1.0f); continue; }
		const FAutonOutcome* Outcome = Mind.Outcomes.FindByPredicate([&](const FAutonOutcome& Entry) { return Entry.Action == Action.Tag; });
		float Cost = Action.Cost * (Outcome ? Outcome->CostMultiplier() : 1.0f);
		if (Action.TargetPredicate.IsValid())
		{
			if (const FAutonBelief* Target = ChooseTarget(Index, Action.TargetPredicate))
			{
				// Travel is priced from where the agent is now, not from the previous step.
				const float Meters = static_cast<float>(FVector::Dist(Target->Location, Agent.Hot.Location) / 100.0);
				Cost += Meters * Settings.TravelCostPerMeter / FMath::Max(Agent.Hot.Body.Mobility, 0.1f) + 5.0f * Mind.Memory.DangerAt(Target->Location, Data.Now);
			}
		}
		Costs.Add(Cost);
	}
	return Costs;
}

void FAutonWorld::Think(const int32 Index, FThought& Out)
{
	const FAutonAgent& Agent = Data.Agents[Index];
	FAutonMind& Mind = Data.Minds[Index];
	Mind.NextThink = Data.Now + ThinkInterval(Agent.Lod);
	Mind.Emotion.Decay(Data.Now - Mind.LastThink);
	Mind.LastThink = Data.Now;
	Mind.Facts.RemoveAll([&](const FAutonHeldFact& Fact) { return Fact.Until <= Data.Now; });
	Mind.GoalBias.RemoveAll([&](const FAutonHeldFact& Bias) { return Bias.Until <= Data.Now; });
	Mind.Knowledge.Decay(Data.Now, Settings.Memory);
	Mind.Memory.Decay(Data.Now, Settings.Memory);
	Observe(Index);

	const FAutonState State = ProjectState(Index);
	const TArray<FAutonGoalDef>& Goals = Domain->GetDef().Goals;
	struct FRanked { float Score; int32 Goal; };
	TArray<FRanked, TInlineAllocator<32>> Ranked;
	Mind.LastScores.Reset();
	const int32 CurrentGoal = Mind.Goal.IsValid() && Mind.Plan.IsValidIndex(Mind.Step) ? Domain->FindGoal(Mind.Goal) : INDEX_NONE;
	float CurrentScore = 0.0f;
	for (int32 Goal = 0; Goal < Goals.Num(); ++Goal)
	{
		float Score = Domain->ScoreGoal(Goal, State);
		if (const FAutonHeldFact* Bias = Mind.GoalBias.FindByPredicate([&](const FAutonHeldFact& Entry) { return Entry.Fact == Goals[Goal].Tag; }))
		{
			if (!Domain->IsGoalMet(Goal, State)) { Score += Bias->Value; }
		}
		FAutonHeldFact& Debug = Mind.LastScores.AddDefaulted_GetRef();
		Debug.Fact = Goals[Goal].Tag;
		Debug.Value = Score;
		if (Goal == CurrentGoal) { CurrentScore = Score; }
		if (Score >= Goals[Goal].MinScore) { Ranked.Add({ Score, Goal }); }
	}
	Ranked.Sort([](const FRanked& A, const FRanked& B) { return A.Score != B.Score ? A.Score > B.Score : A.Goal < B.Goal; });

	const FAutonActionCosts Costs = MakeCosts(Index);
	if (CurrentGoal != INDEX_NONE)
	{
		TArray<int32, TInlineAllocator<16>> Rest;
		for (int32 Step = Mind.Step; Step < Mind.Plan.Num(); ++Step) { Rest.Add(Domain->FindAction(Mind.Plan[Step])); }
		const bool bValid = CurrentScore >= Goals[CurrentGoal].MinScore && Domain->IsPlanValid(Rest, CurrentGoal, State, Costs);
		const bool bOutranked = !Ranked.IsEmpty() && Ranked[0].Goal != CurrentGoal && Ranked[0].Score > CurrentScore * Settings.InterruptFactor;
		if (bValid && !bOutranked) { Mind.GoalScore = CurrentScore; Out.bReused = true; return; }
		// Repair before replanning: later steps may still work from here.
		if (!bOutranked && CurrentScore >= Goals[CurrentGoal].MinScore)
		{
			for (int32 Skip = 1; Skip < Rest.Num(); ++Skip)
			{
				if (!Domain->IsPlanValid(TConstArrayView<int32>(Rest).RightChop(Skip), CurrentGoal, State, Costs)) { continue; }
				Mind.Step += Skip;
				Mind.bRestartPlan = true;
				++Mind.Revision;
				Out.bReused = true;
				return;
			}
		}
	}
	FAutonPlannerLimits Limits;
	Limits.MaxNodes = Settings.MaxPlannerNodes;
	Out.bReplan = true;
	const int32 Attempts = FMath::Min(Ranked.Num(), 4);
	for (int32 Attempt = 0; Attempt < Attempts; ++Attempt)
	{
		TArray<int32> Plan;
		FAutonPlannerStats Stats;
		const bool bFound = Domain->PlanGoal(Ranked[Attempt].Goal, State, Costs, Limits, Plan, &Stats);
		Out.Nodes += Stats.NodesExpanded + Stats.MethodsTried;
		if (!bFound || Plan.IsEmpty()) { continue; }
		Mind.Goal = Goals[Ranked[Attempt].Goal].Tag;
		Mind.GoalScore = Ranked[Attempt].Score;
		Mind.Plan.Reset();
		for (const int32 Action : Plan) { Mind.Plan.Add(Domain->GetDef().Actions[Action].Tag); }
		Mind.Step = 0;
		Mind.bRestartPlan = true;
		++Mind.Revision;
		return;
	}
	Mind.Goal = FGameplayTag();
	Mind.GoalScore = 0.0f;
	Mind.Plan.Reset();
	Mind.Step = 0;
	Mind.bRestartPlan = true;
	++Mind.Revision;
}

void FAutonWorld::AbandonPlan(const int32 Index)
{
	FAutonMind& Mind = Data.Minds[Index];
	Mind.Goal = FGameplayTag();
	Mind.Plan.Reset();
	Mind.Step = 0;
	Mind.Phase = EAutonPhase::Idle;
	Mind.Target = 0;
	++Mind.Revision;
	Data.Agents[Index].Hot.bTraveling = false;
	if (Data.Agents[Index].Hot.Body.IsAlive()) { Mind.NextThink = Data.Now; }
}

bool FAutonWorld::IsClaimedByAlly(const int32 Index, const FGameplayTag Action, const FAutonId Target) const
{
	bool bClaimed = false;
	ForNeighbours(Data.Agents[Index].Hot.Location, Settings.SightRadius, [&](const int32 Other)
	{
		const FAutonMind& Mind = Data.Minds[Other];
		bClaimed = Other != Index && Data.Agents[Other].Faction == Data.Agents[Index].Faction && Data.Agents[Other].Hot.Body.IsAlive()
			&& Mind.Phase != EAutonPhase::Idle && Mind.Target == Target && Mind.CurrentAction() == Action;
		return !bClaimed;
	});
	return bClaimed;
}

void FAutonWorld::StartStep(const int32 Index)
{
	FAutonAgent& Agent = Data.Agents[Index];
	FAutonMind& Mind = Data.Minds[Index];
	const int32 ActionIndex = Domain->FindAction(Mind.CurrentAction());
	if (ActionIndex == INDEX_NONE) { AbandonPlan(Index); return; }
	const FAutonActionDef& Action = Domain->GetDef().Actions[ActionIndex];
	FVector Destination = Agent.Hot.Location;
	Mind.Target = 0;
	if (Action.TargetPredicate.IsValid())
	{
		const FAutonBelief* Target = ChooseTarget(Index, Action.TargetPredicate);
		if (!Target) { FinishStep(Index, false); return; }
		Mind.Target = Target->Subject;
		Destination = Target->Location;
		if (Action.Tag == Action_Attack && !Agent.Hot.bEmbodied)
		{
			// Stop within range. Two fighters who each charged at the other's old
			// position would swap places, forever if the steps are long.
			const double Range = Settings.SightRadius * 0.4;
			const FVector Offset = Agent.Hot.Location - Destination;
			Destination = Offset.Size() <= Range ? Agent.Hot.Location : Destination + Offset.GetSafeNormal() * Range;
		}
		// One helper or investigator is enough; the rest of the group moves on.
		if ((Action.Tag == Action_Investigate || Action.Tag == Action_TreatOther) && IsClaimedByAlly(Index, Action.Tag, Mind.Target))
		{
			Mind.Knowledge.Forget(Mind.Target, Action.TargetPredicate);
			AbandonPlan(Index);
			return;
		}
	}
	else if (Action.Tag == Action_Flee)
	{
		FVector Away = FVector::ZeroVector;
		for (const FAutonBelief& Belief : Mind.Knowledge.Beliefs)
		{
			if (Belief.Predicate == Belief_Hostile) { Away += (Agent.Hot.Location - Belief.Location).GetSafeNormal2D(); }
		}
		Destination += (Away.IsNearlyZero() ? FVector::ForwardVector : Away.GetSafeNormal2D()) * Settings.SightRadius * 1.6;
	}
	else if (Action.Tag == Action_Explore)
	{
		FRandomStream Random(Mind.Seed);
		double BestScore = -MAX_dbl;
		for (int32 Try = 0; Try < 6; ++Try)
		{
			const double Angle = Random.FRandRange(0.0f, UE_TWO_PI);
			const FVector Candidate = Agent.Hot.Location + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Random.FRandRange(0.8f, 2.0f) * Settings.SightRadius;
			const double Score = -Mind.Memory.VisitsAt(Candidate) - 10.0 * Mind.Memory.DangerAt(Candidate, Data.Now);
			if (Score > BestScore) { BestScore = Score; Destination = Candidate; }
		}
		Mind.Seed = Random.GetCurrentSeed();
	}
	Agent.bSurrendered = false;
	Agent.Hot.Destination = Destination;
	Agent.Hot.bTraveling = !Agent.Hot.Location.Equals(Destination, 1.0);
	++Mind.Revision;
	Mind.Phase = EAutonPhase::Traveling;
	if (!Agent.Hot.bTraveling) { NotifyArrived(Agent.Id, Mind.Revision); }
}

bool FAutonWorld::NotifyArrived(const FAutonId Id, const int32 Revision)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE || Data.Minds[Index].Revision != Revision || Data.Minds[Index].Phase != EAutonPhase::Traveling) { return false; }
	FAutonMind& Mind = Data.Minds[Index];
	const int32 Action = Domain->FindAction(Mind.CurrentAction());
	if (Action == INDEX_NONE) { AbandonPlan(Index); return false; }
	Data.Agents[Index].Hot.bTraveling = false;
	Mind.Phase = EAutonPhase::Acting;
	Mind.StepDeadline = Data.Now + Domain->GetDef().Actions[Action].DurationSeconds;
	Mind.Memory.Visit(Data.Agents[Index].Hot.Location, Data.Now, Settings.Memory);
	return true;
}

bool FAutonWorld::NotifyFailed(const FAutonId Id, const int32 Revision, const bool bTargetUnreachable)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE || Data.Minds[Index].Revision != Revision || Data.Minds[Index].Phase == EAutonPhase::Idle) { return false; }
	FAutonMind& Mind = Data.Minds[Index];
	if (bTargetUnreachable && Mind.Target != 0)
	{
		FAutonBelief Blocked;
		Blocked.Subject = Mind.Target;
		Blocked.Predicate = Belief_Blocked;
		Blocked.Location = Data.Agents[Index].Hot.Destination;
		Blocked.Time = Data.Now;
		Blocked.Source = EAutonSource::Inferred;
		Mind.Knowledge.Learn(Blocked, Data.Now, Settings.Memory);
	}
	FinishStep(Index, false);
	return true;
}

void FAutonWorld::FinishStep(const int32 Index, const bool bSuccess)
{
	FAutonMind& Mind = Data.Minds[Index];
	const FGameplayTag Action = Mind.CurrentAction();
	if (!Action.IsValid()) { return; } // The action itself replaced the plan.
	Mind.GetOutcome(Action).Record(bSuccess);
	++Mind.Revision;
	if (bSuccess)
	{
		++LastStep.StepsCompleted;
		Mind.Phase = EAutonPhase::Idle;
		if (++Mind.Step < Mind.Plan.Num())
		{
			StartStep(Index);
			return;
		}
		Experience(Index, Event_Success, 0, 0.1f, 0.3f);
		AbandonPlan(Index);
		return;
	}
	++LastStep.StepsFailed;
	Experience(Index, Event_Failure, Mind.Target, 0.2f, -0.2f);
	AbandonPlan(Index);
	// Do not retry in the same instant.
	Mind.NextThink = Data.Now + FMath::Min(ThinkInterval(Data.Agents[Index].Lod), 5.0f);
}

void FAutonWorld::Experience(const int32 Index, const FGameplayTag Event, const FAutonId Subject, const float Importance, const float Valence)
{
	FAutonMind& Mind = Data.Minds[Index];
	FAutonEpisode Episode;
	Episode.Event = Event;
	Episode.Subject = Subject;
	Episode.Location = Data.Agents[Index].Hot.Location;
	Episode.Time = Data.Now;
	Episode.Importance = Importance;
	Episode.Valence = Valence;
	Mind.Memory.Remember(Episode, Settings.Memory);
	Mind.Emotion.Appraise(Episode, Mind.Personality);
	if (Valence < -0.5f) { Mind.Memory.MarkDanger(Episode.Location, Importance, Data.Now, Settings.Memory); }
}

bool FAutonWorld::LearnBelief(const int32 Index, const FAutonBelief& Belief)
{
	FAutonMind& Mind = Data.Minds[Index];
	if (Belief.Subject == Data.Agents[Index].Id || !Mind.Knowledge.Learn(Belief, Data.Now, Settings.Memory)) { return false; }
	if (Belief.Predicate == Belief_Reputation && Belief.Source == EAutonSource::Communicated)
	{
		// Hearsay moves an opinion; it takes several credible reports to make an enemy.
		Mind.GetRelationship(Belief.Subject).Change(0.2f * Belief.Value * Belief.Confidence, 0.3f * Belief.Value * Belief.Confidence, 0.0f, 0.0f);
	}
	if (Belief.Predicate == Belief_Hostile || Belief.Predicate == Belief_Disturbance || Belief.Predicate == Belief_Injured) { Wake(Data.Agents[Index].Id); }
	return true;
}

bool FAutonWorld::Tell(const FAutonId Id, const FAutonBelief& Belief)
{
	const int32 Index = FindAgent(Id);
	return Index != INDEX_NONE && Data.Agents[Index].bHasMind && LearnBelief(Index, Belief);
}

void FAutonWorld::TellNews(const int32 Speaker, const int32 Listener)
{
	const FAutonRelationship* Relation = Data.Minds[Listener].FindRelationship(Data.Agents[Speaker].Id);
	const float Trust = Relation ? Relation->Trust : 0.0f;
	if (Trust < -0.8f) { return; }
	TArray<FAutonBelief> News;
	Data.Minds[Speaker].Knowledge.SelectNews(Data.Now, Settings.Memory, 6, News);
	for (const FAutonBelief& Item : News)
	{
		LearnBelief(Listener, FAutonKnowledge::Relay(Item, Data.Agents[Speaker].Id, Trust, Data.Now, Settings.Memory));
	}
}

void FAutonWorld::Converse(const FAutonId A, const FAutonId B)
{
	const int32 First = FindAgent(A);
	const int32 Second = FindAgent(B);
	if (First == INDEX_NONE || Second == INDEX_NONE || First == Second) { return; }
	if (!Data.Agents[First].bHasMind || !Data.Agents[Second].bHasMind) { return; }
	TellNews(First, Second);
	TellNews(Second, First);
	Data.Minds[First].GetRelationship(B).Change(0.03f, 0.05f, 0.0f, 0.1f);
	Data.Minds[Second].GetRelationship(A).Change(0.03f, 0.05f, 0.0f, 0.1f);
	Data.Agents[First].Hot.Needs.Social = Data.Agents[Second].Hot.Needs.Social = 0.0f;
	Experience(First, Event_Conversation, B, 0.2f, 0.4f);
	Experience(Second, Event_Conversation, A, 0.2f, 0.4f);

	// Barter: somebody hungry and somebody with food to spare may agree on a price.
	for (const auto& [Buyer, Seller] : { MakeTuple(First, Second), MakeTuple(Second, First) })
	{
		FAutonMind& Buying = Data.Minds[Buyer];
		FAutonMind& Selling = Data.Minds[Seller];
		const float Price = 4.0f + 4.0f * Selling.Personality.Greed;
		if (Data.Agents[Buyer].Hot.Needs.Hunger < 0.4f || Buying.GetItem(Inv_Food) >= 1.0f || Selling.GetItem(Inv_Food) < 2.0f || Buying.Money < Price) { continue; }
		Buying.Money -= Price;
		Selling.Money += Price;
		Buying.AddItem(Inv_Food, 1.0f);
		Selling.AddItem(Inv_Food, -1.0f);
		Buying.GetRelationship(Data.Agents[Seller].Id).Change(0.05f, 0.05f, 0.0f, 0.05f);
		Experience(Buyer, Event_Trade, Data.Agents[Seller].Id, 0.2f, 0.3f);
		Experience(Seller, Event_Trade, Data.Agents[Buyer].Id, 0.2f, 0.3f);
	}
}

void FAutonWorld::Harm(const FAutonId Victim, const FAutonId Attacker, const float Amount)
{
	const int32 Index = FindAgent(Victim);
	if (Index == INDEX_NONE || !(Amount > 0.0f)) { return; }
	FAutonBody Body = Data.Agents[Index].Hot.Body;
	Body.Health -= Amount;
	Body.Pain += Amount;
	Body.Mobility -= 0.4f * Amount;
	Body.Bleeding += 0.1f * Amount;
	SetBody(Victim, Body, Attacker);
}

void FAutonWorld::SetBody(const FAutonId Id, const FAutonBody& NewBody, const FAutonId Cause)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE) { return; }
	FAutonAgent& Agent = Data.Agents[Index];
	const FAutonBody Old = Agent.Hot.Body;
	Agent.Hot.Body = NewBody;
	Agent.Hot.Body.Sanitize();
	const float Lost = Old.Health - Agent.Hot.Body.Health;
	const bool bImpaired = Agent.Hot.Body.Mobility < Old.Mobility - 0.05f || Agent.Hot.Body.Manipulation < Old.Manipulation - 0.05f;
	if (Lost <= 0.001f && !bImpaired) { return; }
	const int32 Attacker = FindAgent(Cause);

	if (Agent.bHasMind)
	{
		Experience(Index, Event_Harmed, Cause, FMath::Clamp(0.5f + Lost, 0.0f, 1.0f), -1.0f);
		if (Attacker != INDEX_NONE && Attacker != Index)
		{
			FAutonMind& Mind = Data.Minds[Index];
			Mind.GetRelationship(Cause).Change(-0.6f, -0.8f, FMath::Clamp(Lost * 2.0f, 0.1f, 0.6f), 0.1f);
			FAutonBelief Belief;
			Belief.Subject = Cause;
			Belief.Time = Data.Now;
			// Pain reveals roughly where the attack came from, not who stands behind a wall.
			Belief.Source = EAutonSource::Inferred;
			Belief.Confidence = 0.8f;
			Belief.Location = Data.Agents[Attacker].Hot.Location;
			Belief.Predicate = Belief_Hostile;
			Belief.Value = Data.Agents[Attacker].bArmed ? 1.0f : 0.4f;
			Mind.Knowledge.Learn(Belief, Data.Now, Settings.Memory);
			Belief.Source = EAutonSource::Observed;
			Belief.Confidence = 1.0f;
			Belief.Predicate = Belief_Reputation;
			Belief.Value = -1.0f;
			Mind.Knowledge.Learn(Belief, Data.Now, Settings.Memory);
		}
		Wake(Id, bImpaired);
	}
	// Witnesses judge by whom they like better.
	const FVector Location = Agent.Hot.Location;
	const FName VictimFaction = Agent.Faction;
	if (Attacker != INDEX_NONE)
	{
		TArray<int32, TInlineAllocator<16>> Witnesses;
		ForNeighbours(Location, Settings.SightRadius, [&](const int32 Other)
		{
			if (Other != Index && Other != Attacker && Data.Agents[Other].bHasMind && !Data.Agents[Other].Hot.bEmbodied && Data.Agents[Other].Hot.Body.IsAlive()) { Witnesses.Add(Other); }
			return Witnesses.Num() < 16;
		});
		for (const int32 Witness : Witnesses)
		{
			FAutonMind& Mind = Data.Minds[Witness];
			const FAutonRelationship* ToVictim = Mind.FindRelationship(Id);
			const float Care = (ToVictim ? ToVictim->Affinity : 0.0f) + (Data.Agents[Witness].Faction == VictimFaction ? 0.6f : 0.0f);
			const bool bProvoked = IsHostile(Witness, Index);
			if (!bProvoked && Care > 0.0f) { Mind.GetRelationship(Cause).Change(-0.4f * Care, -0.6f * Care, 0.2f, 0.0f); }
			Experience(Witness, Event_Threatened, Cause, 0.4f, bProvoked ? -0.1f : -0.6f);
			SeeAgentAt(Witness, Attacker, 1.0f);
			SeeAgentAt(Witness, Index, 1.0f);
			Wake(Data.Agents[Witness].Id);
		}
	}
	if (!Data.Agents[Index].Hot.Body.IsAlive() && Old.IsAlive()) { Die(Index, Cause); }
}

void FAutonWorld::Die(const int32 Index, const FAutonId Cause)
{
	AbandonPlan(Index);
	FAutonAgent& Agent = Data.Agents[Index];
	Agent.Hot.Body.Health = 0.0f;
	Data.Minds[Index].NextThink = MAX_dbl;
	TArray<int32, TInlineAllocator<16>> Witnesses;
	ForNeighbours(Agent.Hot.Location, Settings.SightRadius, [&](const int32 Other)
	{
		if (Other != Index && Data.Agents[Other].bHasMind && !Data.Agents[Other].Hot.bEmbodied && Data.Agents[Other].Hot.Body.IsAlive()) { Witnesses.Add(Other); }
		return Witnesses.Num() < 16;
	});
	for (const int32 Witness : Witnesses)
	{
		const FAutonRelationship* Relation = Data.Minds[Witness].FindRelationship(Agent.Id);
		const float Affinity = Relation ? Relation->Affinity : 0.0f;
		Experience(Witness, Event_SawDeath, Agent.Id, 0.8f, Affinity < -0.5f ? 0.1f : -0.7f);
		SeeAgentAt(Witness, Index, 1.0f);
	}
}

void FAutonWorld::Disturb(const FVector& Location, const float Radius, const float Intensity)
{
	const FAutonId EventId = FirstEventId + Data.NextId++;
	TArray<int32> Heard;
	if (Grid.IsEmpty()) { RebuildGrid(); }
	ForNeighbours(Location, Radius, [&](const int32 Other) { Heard.Add(Other); return true; });
	for (const int32 Index : Heard)
	{
		FAutonMind& Mind = Data.Minds[Index];
		if (!Data.Agents[Index].bHasMind || !Data.Agents[Index].Hot.Body.IsAlive()) { continue; }
		const double Distance = FVector::Dist(Location, Data.Agents[Index].Hot.Location);
		const float Clarity = static_cast<float>(1.0 - Distance / FMath::Max(Radius, 1.0f)) * FMath::Clamp(Intensity, 0.0f, 1.0f);
		FRandomStream Random(Mind.Seed);
		FAutonBelief Belief;
		Belief.Subject = EventId;
		Belief.Predicate = Belief_Disturbance;
		// The further away, the less sure the listener is where it was.
		Belief.Location = Location + Random.VRand().GetSafeNormal2D() * Distance * 0.15 * Random.GetFraction();
		Belief.Confidence = FMath::Clamp(0.3f + 0.7f * Clarity, 0.0f, 1.0f);
		Belief.Source = EAutonSource::Inferred;
		Belief.Time = Data.Now;
		Mind.Seed = Random.GetCurrentSeed();
		LearnBelief(Index, Belief);
		if (Clarity > 0.5f) { Experience(Index, Event_Disturbance, EventId, Clarity, -0.3f); }
	}
}

void FAutonWorld::ScheduleEvent(const FAutonWorldEvent& Event) { Data.Events.Add(Event); }

void FAutonWorld::RunEvent(const FAutonWorldEvent& Event)
{
	switch (Event.Type)
	{
	case EAutonWorldEvent::Weather: SetWeather(Event.Region, Event.Value); break;
	case EAutonWorldEvent::SiteDestroyed:
		SetSiteUsable(Event.Site, false);
		if (const FAutonSite* Site = FindSite(Event.Site)) { Disturb(Site->Location, Event.Radius, Event.Value); }
		break;
	case EAutonWorldEvent::SiteRestored: SetSiteUsable(Event.Site, true); break;
	case EAutonWorldEvent::Disturbance: Disturb(Event.Location, Event.Radius, Event.Value); break;
	}
}

void FAutonWorld::SetWeather(const FName RegionName, const float Severity)
{
	FAutonRegion* Region = Data.Regions.FindByPredicate([&](const FAutonRegion& Entry) { return Entry.Name == RegionName; });
	if (!Region) { return; }
	const bool bWorse = Severity > Region->Weather + 0.2f;
	Region->Weather = FMath::Clamp(Severity, 0.0f, 1.0f);
	if (!bWorse) { return; }
	for (const FAutonAgent& Agent : Data.Agents) { if (Region->Bounds.IsInsideOrOn(Agent.Hot.Location)) { Wake(Agent.Id); } }
}

// Nobody is told. Agents find out by seeing the place or by failing to use it.
void FAutonWorld::SetSiteUsable(const FAutonId Id, const bool bUsable) { if (FAutonSite* Site = FindSite(Id)) { Site->bUsable = bUsable; } }

void FAutonWorld::SetStanding(const FName A, const FName B, const float Standing)
{
	FAutonFactionRelation* Relation = Data.Factions.FindByPredicate([&](const FAutonFactionRelation& Entry) { return (Entry.A == A && Entry.B == B) || (Entry.A == B && Entry.B == A); });
	if (!Relation) { Relation = &Data.Factions.AddDefaulted_GetRef(); Relation->A = A; Relation->B = B; }
	Relation->Standing = FMath::Clamp(Standing, -1.0f, 1.0f);
}

float FAutonWorld::GetStanding(const FName A, const FName B) const
{
	const FAutonFactionRelation* Relation = Data.Factions.FindByPredicate([&](const FAutonFactionRelation& Entry) { return (Entry.A == A && Entry.B == B) || (Entry.A == B && Entry.B == A); });
	return Relation ? Relation->Standing : (A == B ? 0.5f : 0.0f);
}

bool FAutonWorld::ProposeGoal(const FAutonId Id, const FGameplayTag Goal, const float Bias, const float Seconds)
{
	const int32 Index = FindAgent(Id);
	const int32 GoalIndex = Domain->FindGoal(Goal);
	if (Index == INDEX_NONE || GoalIndex == INDEX_NONE || !Domain->GetDef().Goals[GoalIndex].bAllowExternalBias || !FMath::IsFinite(Bias) || !(Seconds > 0.0f)) { return false; }
	FAutonMind& Mind = Data.Minds[Index];
	Mind.GoalBias.RemoveAll([&](const FAutonHeldFact& Entry) { return Entry.Fact == Goal; });
	FAutonHeldFact& Entry = Mind.GoalBias.AddDefaulted_GetRef();
	Entry.Fact = Goal;
	Entry.Value = FMath::Clamp(Bias, -0.5f, 0.5f);
	Entry.Until = Data.Now + FMath::Min(Seconds, 3600.0f);
	Wake(Id);
	return true;
}

void FAutonWorld::Wake(const FAutonId Id, const bool bInvalidatePlan)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE || !Data.Agents[Index].Hot.Body.IsAlive()) { return; }
	if (bInvalidatePlan) { AbandonPlan(Index); }
	Data.Minds[Index].NextThink = FMath::Min(Data.Minds[Index].NextThink, Data.Now);
}

void FAutonWorld::SetEmbodied(const FAutonId Id, const bool bEmbodied)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE || Data.Agents[Index].Hot.bEmbodied == bEmbodied) { return; }
	Data.Agents[Index].Hot.bEmbodied = bEmbodied;
	// The plan survives the change; whoever moves the agent now continues the journey.
	if (Data.Minds[Index].Phase == EAutonPhase::Traveling) { Data.Agents[Index].Hot.bTraveling = true; }
}

void FAutonWorld::SetLocation(const FAutonId Id, const FVector& Location)
{
	const int32 Index = FindAgent(Id);
	if (Index != INDEX_NONE && !Location.ContainsNaN()) { Data.Agents[Index].Hot.Location = Location; }
}

void FAutonWorld::SetLod(const FAutonId Id, const EAutonLod Lod)
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE || Data.Agents[Index].Lod == Lod) { return; }
	const bool bFiner = Lod < Data.Agents[Index].Lod;
	Data.Agents[Index].Lod = Lod;
	if (bFiner) { Data.Minds[Index].NextThink = FMath::Min(Data.Minds[Index].NextThink, Data.Now + ThinkInterval(Lod)); }
}

TArray<int32> FAutonWorld::AssignObjectives(TConstArrayView<FAutonId> Members, TConstArrayView<FAutonObjective> Objectives) const
{
	struct FPair { double Cost; int32 Member; int32 Objective; };
	TArray<FPair> Pairs;
	for (int32 Member = 0; Member < Members.Num(); ++Member)
	{
		const int32 Index = FindAgent(Members[Member]);
		if (Index == INDEX_NONE || !Data.Agents[Index].Hot.Body.IsAlive()) { continue; }
		const FAutonHot& Hot = Data.Agents[Index].Hot;
		for (int32 Objective = 0; Objective < Objectives.Num(); ++Objective)
		{
			Pairs.Add({ FVector::Dist(Hot.Location, Objectives[Objective].Location) / FMath::Max(Hot.CurrentSpeed() * Hot.Body.Health, 1.0f), Member, Objective });
		}
	}
	Pairs.Sort([](const FPair& A, const FPair& B) { return A.Cost != B.Cost ? A.Cost < B.Cost : A.Member != B.Member ? A.Member < B.Member : A.Objective < B.Objective; });
	TArray<int32> Result;
	Result.Init(INDEX_NONE, Members.Num());
	TArray<int32> Taken;
	Taken.SetNumZeroed(Objectives.Num());
	for (const FPair& Pair : Pairs)
	{
		if (Result[Pair.Member] != INDEX_NONE || Taken[Pair.Objective] >= Objectives[Pair.Objective].Slots) { continue; }
		Result[Pair.Member] = Pair.Objective;
		++Taken[Pair.Objective];
	}
	return Result;
}

FName FAutonWorld::FindRegion(const FVector& Location) const
{
	const FAutonRegion* Region = Data.Regions.FindByPredicate([&](const FAutonRegion& Entry) { return Entry.Bounds.IsInsideOrOn(Location); });
	return Region ? Region->Name : NAME_None;
}

int32 FAutonWorld::CountPopulation(const FName Region, const bool bAliveOnly) const
{
	int32 Count = 0;
	for (const FAutonAgent& Agent : Data.Agents) { Count += (!bAliveOnly || Agent.Hot.Body.IsAlive()) && FindRegion(Agent.Hot.Location) == Region ? 1 : 0; }
	return Count;
}

FString FAutonWorld::Describe(const FAutonId Id) const
{
	const int32 Index = FindAgent(Id);
	if (Index == INDEX_NONE) { return TEXT("unknown agent"); }
	const FAutonAgent& Agent = Data.Agents[Index];
	const FAutonMind& Mind = Data.Minds[Index];
	TStringBuilder<4096> Out;
	Out.Appendf(TEXT("%s #%lld  %s / %s  LOD %s%s\n"), *Agent.Name, Agent.Id, *Agent.Faction.ToString(), *Agent.Occupation.ToString(),
		*StaticEnum<EAutonLod>()->GetNameStringByValue(static_cast<int64>(Agent.Lod)), Agent.Hot.bEmbodied ? TEXT(" (actor)") : TEXT(""));
	Out.Appendf(TEXT("Health %.2f  mobility %.2f  hands %.2f  pain %.2f\n"), Agent.Hot.Body.Health, Agent.Hot.Body.Mobility, Agent.Hot.Body.Manipulation, Agent.Hot.Body.Pain);
	Out.Appendf(TEXT("Hunger %.2f  thirst %.2f  fatigue %.2f  social %.2f  money %.0f\n"), Agent.Hot.Needs.Hunger, Agent.Hot.Needs.Thirst, Agent.Hot.Needs.Fatigue, Agent.Hot.Needs.Social, Mind.Money);
	Out.Appendf(TEXT("Fear %.2f  anger %.2f  stress %.2f  joy %.2f\n"), Mind.Emotion.Fear, Mind.Emotion.Anger, Mind.Emotion.Stress, Mind.Emotion.Joy);
	Out.Appendf(TEXT("Goal %s (%.2f)  %s\n"), *Mind.Goal.ToString(), Mind.GoalScore, *StaticEnum<EAutonPhase>()->GetNameStringByValue(static_cast<int64>(Mind.Phase)));
	for (int32 Step = 0; Step < Mind.Plan.Num(); ++Step) { Out.Appendf(TEXT("  %s %s\n"), Step == Mind.Step ? TEXT(">") : TEXT(" "), *Mind.Plan[Step].ToString()); }
	TArray<FAutonHeldFact> Scores = Mind.LastScores;
	Scores.StableSort([](const FAutonHeldFact& A, const FAutonHeldFact& B) { return A.Value > B.Value; });
	Out.Append(TEXT("Utility:"));
	for (int32 Score = 0; Score < FMath::Min(Scores.Num(), 5); ++Score) { Out.Appendf(TEXT(" %s %.2f"), *Scores[Score].Fact.GetTagLeafName().ToString(), Scores[Score].Value); }
	Out.Append(TEXT("\nBeliefs:\n"));
	for (int32 Item = 0; Item < FMath::Min(Mind.Knowledge.Beliefs.Num(), 12); ++Item)
	{
		const FAutonBelief& Belief = Mind.Knowledge.Beliefs[Item];
		Out.Appendf(TEXT("  %s of %lld = %.2f  %s, confidence %.2f\n"), *Belief.Predicate.ToString(), Belief.Subject, Belief.Value,
			*StaticEnum<EAutonSource>()->GetNameStringByValue(static_cast<int64>(Belief.Source)), FAutonKnowledge::Confidence(Belief, Data.Now, Settings.Memory));
	}
	Out.Append(TEXT("Relationships:\n"));
	for (int32 Item = 0; Item < FMath::Min(Mind.Relationships.Num(), 8); ++Item)
	{
		const FAutonRelationship& Relation = Mind.Relationships[Item];
		Out.Appendf(TEXT("  %lld trust %.2f affinity %.2f fear %.2f\n"), Relation.Other, Relation.Trust, Relation.Affinity, Relation.Fear);
	}
	return Out.ToString();
}
