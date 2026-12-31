#include "AutonDialogue.h"
#include "AutonScenarios.h"
#include "AutonSenses.h"
#include "AutonTags.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, AutonomousAITests)

#if WITH_DEV_AUTOMATION_TESTS
using namespace AutonTags;

#define AUTON_TEST(Class, Name) IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "AutonomousAI." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace
{
	FAutonCondition Need(const FGameplayTag Fact, const float Value = 1.0f) { FAutonCondition Out; Out.Fact = Fact; Out.Value = Value; return Out; }
	FAutonEffect Make(const FGameplayTag Fact, const float Value = 1.0f) { FAutonEffect Out; Out.Fact = Fact; Out.Value = Value; return Out; }
	FAutonActionDef Act(const FGameplayTag Tag, const float Cost, TArray<FAutonCondition> Pre, TArray<FAutonEffect> Effects)
	{
		FAutonActionDef Out; Out.Tag = Tag; Out.Cost = Cost; Out.Preconditions = MoveTemp(Pre); Out.Effects = MoveTemp(Effects); return Out;
	}
	FAutonId Person(FAutonWorld& World, const FVector& Location, const FName Faction = TEXT("Miners"), const bool bArmed = false)
	{
		const FAutonId Id = AutonScenarios::AddPerson(World, TEXT("Test"), Location, Faction, 100 + static_cast<int32>(World.Data.NextId), bArmed);
		World.Data.Agents[World.FindAgent(Id)].Hot.Needs = FAutonNeeds();
		World.Data.Minds[World.FindAgent(Id)].Schedule.Reset();
		World.Data.Minds[World.FindAgent(Id)].Inventory.Reset();
		return Id;
	}
	FAutonMind& Mind(FAutonWorld& World, const FAutonId Id) { return World.Data.Minds[World.FindAgent(Id)]; }
	FAutonAgent& Agent(FAutonWorld& World, const FAutonId Id) { return World.Data.Agents[World.FindAgent(Id)]; }
	FAutonBelief Fact(const FAutonId Subject, const FGameplayTag Predicate, const double Time, const FVector& Location = FVector::ZeroVector)
	{
		FAutonBelief Out; Out.Subject = Subject; Out.Predicate = Predicate; Out.Time = Time; Out.Location = Location; return Out;
	}
}

AUTON_TEST(FAutonPlannerTest, "Planning.Goap")
bool FAutonPlannerTest::RunTest(const FString&)
{
	// Two routes to the goal: one short and dear, one long and cheap.
	FAutonDomainDef Def;
	Def.Actions = { Act(Action_Attack, 9, {}, { Make(Done_Safe) }), Act(Action_Work, 1, {}, { Make(Inv_Goods) }),
		Act(Action_SellGoods, 1, { Need(Inv_Goods) }, { Make(Self_Money, 10) }), Act(Action_Flee, 1, { Need(Self_Money, 5) }, { Make(Done_Safe) }) };
	FAutonGoalDef Goal; Goal.Tag = Goal_Survive; Goal.Desired = { Need(Done_Safe) };
	Def.Goals = { Goal };
	TArray<FString> Errors;
	const TSharedPtr<const FAutonDomain> Domain = FAutonDomain::Build(Def, Errors);
	if (!TestTrue(TEXT("Domain builds"), Domain.IsValid())) { return false; }
	TArray<int32> Plan;
	const FAutonState Start = Domain->MakeState();
	FAutonActionCosts Costs = Domain->MakeDefaultCosts();
	TestTrue(TEXT("Finds a plan"), Domain->PlanGoap(0, Start, Costs, FAutonPlannerLimits(), Plan));
	TestEqual(TEXT("Cheapest route"), Plan, TArray<int32>({ 1, 2, 3 }));
	TestTrue(TEXT("Plan is valid"), Domain->IsPlanValid(Plan, 0, Start, Costs));
	FAutonPlannerLimits Short; Short.MaxPlanLength = 2;
	TestTrue(TEXT("Finds the short route when length is limited"), Domain->PlanGoap(0, Start, Costs, Short, Plan));
	TestEqual(TEXT("Dear but short"), Plan, TArray<int32>({ 0 }));
	Costs[3] = -1.0f;
	TestTrue(TEXT("Uses what the body still can do"), Domain->PlanGoap(0, Start, Costs, FAutonPlannerLimits(), Plan) && Plan == TArray<int32>({ 0 }));
	Costs[0] = -1.0f;
	TestFalse(TEXT("Reports no plan"), Domain->PlanGoap(0, Start, Costs, FAutonPlannerLimits(), Plan));
	FAutonPlannerLimits Tiny; Tiny.MaxNodes = 1;
	FAutonPlannerStats Stats;
	TestFalse(TEXT("Stops at the node budget"), Domain->PlanGoap(0, Start, Domain->MakeDefaultCosts(), Tiny, Plan, &Stats));
	TestTrue(TEXT("Says why"), Stats.bBudgetExhausted);

	Def.Actions[0].Cost = 0.0f;
	Def.Goals[0].RootTask = Task_GetFed;
	TestFalse(TEXT("Rejects free actions and missing tasks"), FAutonDomain::Build(Def, Errors).IsValid());
	TestEqual(TEXT("Reports both"), Errors.Num(), 2);
	return true;
}

AUTON_TEST(FAutonHtnTest, "Planning.Htn")
bool FAutonHtnTest::RunTest(const FString&)
{
	const FAutonWorld World;
	const FAutonDomain& Domain = World.GetDomain();
	FAutonState State = Domain.MakeState();
	for (const FGameplayTag Tag : TArray<FGameplayTag>{ Inv_Food, Inv_Goods, Self_Money }) { Domain.SetFact(State, Tag, 0.0f); }
	Domain.SetFact(State, Need_Hunger, 0.9f);
	const FAutonActionCosts Costs = Domain.MakeDefaultCosts();
	auto Plan = [&]
	{
		TArray<int32> Steps;
		TArray<FGameplayTag> Tags;
		if (Domain.PlanGoal(Domain.FindGoal(Goal_Eat), State, Costs, FAutonPlannerLimits(), Steps)) { for (const int32 Step : Steps) { Tags.Add(Domain.GetDef().Actions[Step].Tag); } }
		return Tags;
	};
	Domain.SetFact(State, Site_Food, 1.0f);
	TestEqual(TEXT("Poor and knows a farm"), Plan(), TArray<FGameplayTag>({ Action_Forage, Action_Eat }));
	Domain.SetFact(State, Site_Market, 1.0f);
	Domain.SetFact(State, Inv_Goods, 1.0f);
	TestEqual(TEXT("Sells first"), Plan(), TArray<FGameplayTag>({ Action_SellGoods, Action_BuyFood, Action_Eat }));
	Domain.SetFact(State, Inv_Food, 1.0f);
	TestEqual(TEXT("Eats what it carries"), Plan(), TArray<FGameplayTag>({ Action_Eat }));
	State = Domain.MakeState();
	Domain.SetFact(State, Need_Hunger, 0.9f);
	Domain.SetFact(State, Self_Money, 20.0f);
	const TArray<FGameplayTag> Ignorant = Plan();
	TestTrue(TEXT("Knowing no source, first finds one"), Ignorant.Num() >= 3 && Ignorant[0] == Action_Explore);
	return true;
}

AUTON_TEST(FAutonKnowledgeTest, "Mind.Knowledge")
bool FAutonKnowledgeTest::RunTest(const FString&)
{
	const FAutonMemorySettings Settings;
	FAutonKnowledge Knowledge;
	const FAutonId Someone = 7;
	TestNull(TEXT("Unknown is not a belief"), Knowledge.Find(Someone, Belief_Seen));
	Knowledge.Learn(Fact(Someone, Belief_Seen, 100.0, FVector(100, 0, 0)), 100.0, Settings);
	const FAutonBelief Rumour = FAutonKnowledge::Relay(Fact(Someone, Belief_Seen, 50.0, FVector(900, 0, 0)), 9, 0.0f, 100.0, Settings);
	TestEqual(TEXT("Hearsay is marked"), Rumour.Source, EAutonSource::Communicated);
	TestEqual(TEXT("Hearsay names its source"), Rumour.Informant, static_cast<int64>(9));
	TestTrue(TEXT("Hearsay is less certain"), Rumour.Confidence < 1.0f);
	TestFalse(TEXT("Old hearsay loses to own eyes"), Knowledge.Learn(Rumour, 100.0, Settings));
	TestEqual(TEXT("Location is kept"), Knowledge.Find(Someone, Belief_Seen)->Location, FVector(100, 0, 0));
	TestTrue(TEXT("Newer credible hearsay is accepted"), Knowledge.Learn(FAutonKnowledge::Relay(Fact(Someone, Belief_Seen, 2000.0, FVector(900, 0, 0)), 9, 1.0f, 2000.0, Settings), 2000.0, Settings));
	const float Fresh = FAutonKnowledge::Confidence(Knowledge.Beliefs[0], 2000.0, Settings);
	TestTrue(TEXT("Confidence halves after the half-life"), FMath::IsNearlyEqual(FAutonKnowledge::Confidence(Knowledge.Beliefs[0], 2000.0 + Settings.ActorHalfLifeSeconds, Settings), Fresh * 0.5f, 0.001f));
	Knowledge.Decay(2000.0 + 20.0 * Settings.ActorHalfLifeSeconds, Settings);
	TestTrue(TEXT("Eventually forgotten"), Knowledge.Beliefs.IsEmpty());
	for (int32 Index = 1; Index <= 500; ++Index) { Knowledge.Learn(Fact(Index, Belief_Seen, Index), 500.0, Settings); }
	TestEqual(TEXT("Memory is bounded"), Knowledge.Beliefs.Num(), Settings.MaxBeliefs);
	TestNotNull(TEXT("Newest is kept"), Knowledge.Find(500, Belief_Seen));
	FAutonBelief Bad = Fact(1000, Belief_Seen, 500.0);
	Bad.Value = NAN;
	TestFalse(TEXT("Invalid numbers are refused"), Knowledge.Learn(Bad, 500.0, Settings));
	return true;
}

AUTON_TEST(FAutonMemoryTest, "Mind.Memory")
bool FAutonMemoryTest::RunTest(const FString&)
{
	const FAutonMemorySettings Settings;
	FAutonMemory Memory;
	auto Remember = [&](const double Time, const float Importance) { FAutonEpisode Episode; Episode.Event = Event_Harmed; Episode.Subject = 5; Episode.Time = Time; Episode.Importance = Importance; Episode.Valence = -1.0f; Memory.Remember(Episode, Settings); };
	Remember(0.0, 1.0f);
	for (int32 Index = 1; Index <= 100; ++Index) { Remember(Index, 0.1f); }
	TestEqual(TEXT("Bounded"), Memory.Episodes.Num(), Settings.MaxEpisodes);
	const FAutonEpisode* Best = Memory.Recall(Event_Harmed, 5, 101.0, Settings);
	TestTrue(TEXT("The important event is recalled over a hundred trifles"), Best && Best->Importance == 1.0f);
	TestEqual(TEXT("Repetition forms a concept"), Memory.FindConcept(Event_Harmed, 5)->Count, 101);
	Memory.Decay(30.0 * 86400.0, Settings);
	TestTrue(TEXT("Episodes fade"), Memory.Episodes.Num() < 5);
	TestNotNull(TEXT("The concept stays"), Memory.FindConcept(Event_Harmed, 5));
	Memory.MarkDanger(FVector(50, 50, 0), 0.8f, 0.0, Settings);
	TestTrue(TEXT("Danger is local"), Memory.DangerAt(FVector(500, 500, 0), 0.0) > 0.7f && Memory.DangerAt(FVector(5000, 0, 0), 0.0) == 0.0f);
	return true;
}

AUTON_TEST(FAutonOmniscienceTest, "World.NoOmniscience")
bool FAutonOmniscienceTest::RunTest(const FString&)
{
	FAutonWorld World;
	const AutonScenarios::FTown Town = AutonScenarios::AddTown(World, FVector::ZeroVector, TEXT("Town"), 1.0f);
	const FVector Far(15000, -15000, 0);
	const FAutonId Id = Person(World, Far);
	AutonScenarios::MakeLocal(World, Id);
	Mind(World, Id).Money = 50.0f;
	Agent(World, Id).Hot.Needs.Hunger = 0.95f;
	World.SetSiteUsable(Town.Market, false);
	World.Wake(Id);
	World.Step(1.0);
	TestEqual(TEXT("Still believes in the market"), Mind(World, Id).Target, Town.Market);
	TestEqual(TEXT("And plans to buy there"), Mind(World, Id).CurrentAction(), FGameplayTag(Action_BuyFood));
	bool bLearned = false;
	bool bAte = false;
	for (int32 Step = 0; Step < 600 && !bAte; ++Step)
	{
		World.Step(30.0);
		const FAutonBelief* Belief = Mind(World, Id).Knowledge.Find(Town.Market, Site_Market);
		bLearned |= Belief && Belief->Value == 0.0f && Belief->Source == EAutonSource::Observed;
		bAte = Agent(World, Id).Hot.Needs.Hunger < 0.2f;
	}
	TestTrue(TEXT("Learns of the closure by going there"), bLearned);
	TestTrue(TEXT("Finds food another way"), bAte);

	// An enemy the agent has not perceived must not influence it.
	FAutonWorld Quiet;
	Quiet.SetStanding(TEXT("Miners"), TEXT("Guards"), -1.0f);
	const FAutonId Miner = Person(Quiet, FVector::ZeroVector);
	const FAutonId Guard = Person(Quiet, FVector(Quiet.Settings.SightRadius * 1.5, 0, 0), TEXT("Guards"), true);
	Mind(Quiet, Guard).NextThink = MAX_dbl;
	Quiet.Wake(Miner);
	Quiet.Step(0.1);
	TestEqual(TEXT("Unseen threat"), Quiet.GetDomain().GetFact(Quiet.ProjectState(Quiet.FindAgent(Miner)), Threat_Level), 0.0f);
	Quiet.SetLocation(Guard, FVector(1000, 0, 0));
	Quiet.Wake(Miner);
	Quiet.Step(0.1);
	TestTrue(TEXT("Seen threat"), Quiet.GetDomain().GetFact(Quiet.ProjectState(Quiet.FindAgent(Miner)), Threat_Level) > 0.5f);
	return true;
}

AUTON_TEST(FAutonSettlementTest, "World.SettlementLivesOnItsOwn")
bool FAutonSettlementTest::RunTest(const FString&)
{
	FAutonWorld World;
	AutonScenarios::BuildSettlement(World, 30, 3);
	TMap<FGameplayTag, int32> Performed;
	int32 LastRevision[30] = {};
	for (int32 Minute = 0; Minute < 3 * 24 * 60; ++Minute)
	{
		World.Step(60.0);
		for (int32 Index = 0; Index < 30; ++Index)
		{
			const FAutonMind& Someone = World.Data.Minds[Index];
			if (Someone.Phase == EAutonPhase::Acting && Someone.Revision != LastRevision[Index]) { LastRevision[Index] = Someone.Revision; ++Performed.FindOrAdd(Someone.CurrentAction()); }
		}
	}
	for (const TPair<FGameplayTag, int32>& Entry : Performed) { AddInfo(FString::Printf(TEXT("%s: %d"), *Entry.Key.ToString(), Entry.Value)); }
	TestEqual(TEXT("Everybody survives three days"), World.CountPopulation(TEXT("Settlement")), 30);
	for (const FGameplayTag Action : TArray<FGameplayTag>{ Action_Work, Action_Eat, Action_Drink, Action_Sleep, Action_Socialize, Action_SellGoods, Action_BuyFood })
	{
		TestTrue(FString::Printf(TEXT("%s happens"), *FGameplayTag(Action).ToString()), Performed.FindRef(Action) >= 10);
	}
	int32 Friendships = 0;
	for (const FAutonMind& Someone : World.Data.Minds) { for (const FAutonRelationship& Relation : Someone.Relationships) { Friendships += Relation.Affinity > 0.1f ? 1 : 0; } }
	TestTrue(TEXT("Relationships form"), Friendships > 10);
	return true;
}

AUTON_TEST(FAutonRumourTest, "World.RumoursSpread")
bool FAutonRumourTest::RunTest(const FString&)
{
	FAutonWorld World;
	const FAutonId Bully = Person(World, FVector(0, 0, 0), TEXT("Drifters"));
	const FAutonId Victim = Person(World, FVector(100, 0, 0));
	const FAutonId Friend = Person(World, FVector(50000, 0, 0));
	const FAutonId Stranger = Person(World, FVector(90000, 0, 0));
	World.Harm(Victim, Bully, 0.2f);
	TestTrue(TEXT("The victim holds a grudge"), Mind(World, Victim).FindRelationship(Bully)->IsHostile());
	TestNull(TEXT("Nobody else knows"), Mind(World, Friend).Knowledge.Find(Bully, Belief_Reputation));
	Mind(World, Friend).GetRelationship(Victim).Trust = 0.8f;
	World.Converse(Victim, Friend);
	World.Converse(Friend, Stranger);
	const FAutonBelief* First = Mind(World, Friend).Knowledge.Find(Bully, Belief_Reputation);
	const FAutonBelief* Second = Mind(World, Stranger).Knowledge.Find(Bully, Belief_Reputation);
	if (!TestNotNull(TEXT("Friend heard"), First) || !TestNotNull(TEXT("Stranger heard"), Second)) { return false; }
	TestEqual(TEXT("Two retellings"), static_cast<int32>(Second->Hops), 2);
	TestEqual(TEXT("From the friend"), Second->Informant, Friend);
	TestTrue(TEXT("Less certain each time"), Second->Confidence < First->Confidence && First->Confidence < 1.0f);
	TestTrue(TEXT("Opinion follows"), Mind(World, Stranger).FindRelationship(Bully)->Affinity < 0.0f);
	TestFalse(TEXT("But hearsay alone makes no enemy"), Mind(World, Stranger).FindRelationship(Bully)->IsHostile());
	return true;
}

AUTON_TEST(FAutonInjuryTest, "World.InjuryChangesDecisions")
bool FAutonInjuryTest::RunTest(const FString&)
{
	auto Decide = [](const float Mobility, const bool bArmed, const float Courage)
	{
		FAutonWorld World;
		World.SetStanding(TEXT("Miners"), TEXT("Guards"), -1.0f);
		const FAutonId Miner = Person(World, FVector::ZeroVector, TEXT("Miners"), bArmed);
		const FAutonId Guard = Person(World, FVector(400, 0, 0), TEXT("Guards"), true);
		Mind(World, Guard).NextThink = MAX_dbl;
		Mind(World, Miner).Personality.Courage = Courage;
		Mind(World, Miner).Personality.Aggression = Courage;
		Agent(World, Miner).Hot.Body.Mobility = Mobility;
		World.Wake(Miner);
		World.Step(0.1);
		return Mind(World, Miner).CurrentAction();
	};
	TestEqual(TEXT("A healthy timid miner runs"), Decide(1.0f, false, 0.2f), FGameplayTag(Action_Flee));
	TestEqual(TEXT("One who cannot walk gives up"), Decide(0.05f, false, 0.2f), FGameplayTag(Action_Surrender));
	TestEqual(TEXT("A brave armed one fights"), Decide(1.0f, true, 0.95f), FGameplayTag(Action_Attack));

	FAutonWorld World;
	const FAutonId Id = Person(World, FVector::ZeroVector);
	AutonScenarios::AddTown(World, FVector::ZeroVector, TEXT("Town"), 1.0f);
	AutonScenarios::MakeLocal(World, Id);
	const float Speed = Agent(World, Id).Hot.CurrentSpeed();
	FAutonBody Body;
	Body.Health = 0.3f;
	Body.Mobility = 0.4f;
	World.SetBody(Id, Body);
	World.Step(0.1);
	TestTrue(TEXT("Walks more slowly"), Agent(World, Id).Hot.CurrentSpeed() < 0.6f * Speed);
	TestEqual(TEXT("Seeks treatment"), Mind(World, Id).Goal, FGameplayTag(Goal_Heal));
	World.Advance(2.0 * 3600.0);
	TestTrue(TEXT("Recovers"), Agent(World, Id).Hot.Body.Health > 0.9f);
	return true;
}

AUTON_TEST(FAutonAdaptationTest, "World.LearnsFromFailure")
bool FAutonAdaptationTest::RunTest(const FString&)
{
	FAutonOutcome Outcome;
	const float Before = Outcome.CostMultiplier();
	for (int32 Index = 0; Index < 5; ++Index) { Outcome.Record(false); }
	const float Bad = Outcome.CostMultiplier();
	for (int32 Index = 0; Index < 20; ++Index) { Outcome.Record(true); }
	TestTrue(TEXT("Failure costs, success restores"), Before == 1.0f && Bad > 1.8f && Outcome.CostMultiplier() < 1.2f);

	// An empty market: after a wasted trip the agent goes to the farm instead.
	FAutonWorld World;
	const AutonScenarios::FTown Town = AutonScenarios::AddTown(World, FVector::ZeroVector, TEXT("Town"), 1.0f);
	World.FindSite(Town.Market)->Stock.Reset();
	World.FindSite(Town.Market)->RegrowthPerHour.Reset();
	const FAutonId Id = Person(World, FVector::ZeroVector);
	AutonScenarios::MakeLocal(World, Id);
	Mind(World, Id).Money = 50.0f;
	Agent(World, Id).Hot.Needs.Hunger = 0.9f;
	bool bForaged = false;
	for (int32 Step = 0; Step < 400 && !bForaged; ++Step) { World.Step(30.0); bForaged = Mind(World, Id).CurrentAction() == Action_Forage; }
	TestTrue(TEXT("Tried the market"), Mind(World, Id).GetOutcome(Action_BuyFood).Failures > 0.0f);
	TestTrue(TEXT("Changed its approach"), bForaged);
	return true;
}

AUTON_TEST(FAutonCooperationTest, "World.Cooperation")
bool FAutonCooperationTest::RunTest(const FString&)
{
	FAutonWorld World;
	TArray<FAutonId> Members;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Members.Add(Person(World, FVector(Index * 300.0, 0, 0)));
		Mind(World, Members[Index]).Personality.Curiosity = 1.0f;
	}
	World.Step(0.1);
	World.Disturb(FVector(500, 3000, 0), 6000.0f, 1.0f);
	World.Step(0.1);
	World.Step(0.1);
	int32 Investigating = 0;
	for (const FAutonId Id : Members) { Investigating += Mind(World, Id).CurrentAction() == Action_Investigate ? 1 : 0; }
	TestEqual(TEXT("One goes to look"), Investigating, 1);
	const FAutonObjective Objectives[] = { { FVector(900, 0, 0), 1 }, { FVector(0, 0, 0), 1 } };
	const TArray<int32> Assigned = World.AssignObjectives(Members, Objectives);
	TestEqual(TEXT("Each objective to the closest member"), Assigned, TArray<int32>({ 1, INDEX_NONE, INDEX_NONE, 0 }));
	return true;
}

AUTON_TEST(FAutonDeterminismTest, "World.ParallelMatchesSerial")
bool FAutonDeterminismTest::RunTest(const FString&)
{
	auto Run = [](const bool bParallel)
	{
		FAutonWorld World;
		World.Settings.bParallel = bParallel;
		AutonScenarios::BuildUprising(World, 11);
		World.SetWeather(TEXT("Settlement"), 0.4f);
		World.Advance(6.0 * 3600.0);
		return World.Checksum();
	};
	const uint32 Serial = Run(false);
	TestNotEqual(TEXT("Checksum exists"), Serial, 0u);
	TestEqual(TEXT("Same world with worker threads"), Run(true), Serial);
	TestEqual(TEXT("And again"), Run(true), Serial);
	return true;
}

AUTON_TEST(FAutonSaveTest, "World.SaveAndLoad")
bool FAutonSaveTest::RunTest(const FString&)
{
	FAutonWorld World;
	AutonScenarios::BuildUprising(World, 5);
	World.Advance(5.0 * 3600.0);
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("Saves"), World.Save(Bytes))) { return false; }
	TestTrue(TEXT("Saving in the background gives the same bytes"), World.SaveAsync().Get() == Bytes);
	FAutonWorld Restored;
	FString Error;
	if (!TestTrue(TEXT("Loads"), Restored.Load(Bytes, Error))) { AddError(Error); return false; }
	TestEqual(TEXT("Nothing is lost"), Restored.Checksum(), World.Checksum());
	World.Advance(12.0 * 3600.0);
	Restored.Advance(12.0 * 3600.0);
	TestEqual(TEXT("Both continue the same way"), Restored.Checksum(), World.Checksum());

	const uint32 Before = Restored.Checksum();
	TArray<uint8> Damaged = Bytes;
	Damaged[Damaged.Num() / 2] ^= 0x40;
	TestFalse(TEXT("Damage is detected"), Restored.Load(Damaged, Error));
	TestFalse(TEXT("Truncation is detected"), Restored.Load(TConstArrayView<uint8>(Bytes).Left(Bytes.Num() / 2), Error));
	TestFalse(TEXT("Other files are refused"), Restored.Load(TArray<uint8>({ 1, 2, 3 }), Error));
	Bytes[4] = 99;
	TestFalse(TEXT("Other versions are refused"), Restored.Load(Bytes, Error));
	TestEqual(TEXT("A failed load changes nothing"), Restored.Checksum(), Before);
	return true;
}

AUTON_TEST(FAutonBudgetTest, "World.Budget")
bool FAutonBudgetTest::RunTest(const FString&)
{
	FAutonWorld World;
	AutonScenarios::BuildRegion(World, 1000, 1);
	World.Settings.MaxThinksPerStep = 20;
	for (const FAutonAgent& Someone : World.Data.Agents) { World.Wake(Someone.Id); }
	World.Step(0.1);
	TestEqual(TEXT("Never more than the budget"), World.LastStep.Thinks, 20);
	TestEqual(TEXT("The rest waits"), World.LastStep.Deferred, 980);
	const double Start = World.Data.Now;
	for (int32 Step = 0; Step < 60; ++Step) { World.Step(0.1); }
	int32 Starved = 0;
	for (const FAutonMind& Someone : World.Data.Minds) { Starved += Someone.LastThink < Start - 0.05 ? 1 : 0; }
	TestEqual(TEXT("Everybody had a turn"), Starved, 0);
	return true;
}

AUTON_TEST(FAutonUprisingTest, "World.Uprising")
bool FAutonUprisingTest::RunTest(const FString&)
{
	// Coarse steps are what distant agents get. They must not change whether there is a fight.
	for (const float StepSeconds : { 60.0f, 5.0f })
	{
	FAutonWorld World;
	World.Settings.MaxStepSeconds = StepSeconds;
	AutonScenarios::BuildUprising(World, 2);
	World.Advance(1800.0);
	int32 Hurt = 0, Hostile = 0, Unharmed = 0;
	for (int32 Index = 0; Index < World.Data.Agents.Num(); ++Index)
	{
		Hurt += World.Data.Minds[Index].Memory.FindConcept(Event_Harmed, 0) || World.Data.Agents[Index].Hot.Body.Health < 0.9f ? 1 : 0;
		Unharmed += World.Data.Agents[Index].Hot.Body.Health > 0.95f ? 1 : 0;
		for (const FAutonRelationship& Relation : World.Data.Minds[Index].Relationships) { Hostile += Relation.IsHostile() ? 1 : 0; }
	}
	AddInfo(FString::Printf(TEXT("steps of %.0f s: hurt %d, unharmed %d, personal enemies %d"), StepSeconds, Hurt, Unharmed, Hostile));
	TestTrue(TEXT("There is a fight"), Hurt > 0);
	TestTrue(TEXT("Not everybody takes part"), Unharmed > 0);
	TestTrue(TEXT("It leaves grudges"), Hostile > 0);
	}
	return true;
}

AUTON_TEST(FAutonDialogueTest, "Dialogue.Validation")
bool FAutonDialogueTest::RunTest(const FString&)
{
	FAutonWorld World;
	const FAutonId Id = Person(World, FVector::ZeroVector);
	const FAutonDialogueRequest Request = AutonDialogue::MakeRequest(World, Id, TEXT("Hello"));
	FAutonDialogueReply Reply;
	FString Error;
	TestTrue(TEXT("Valid reply"), AutonDialogue::Validate(Request, TEXT("{\"line\":\"Hi\\nthere\",\"goal\":\"Auton.Goal.Socialize\",\"strength\":99}"), Reply, Error));
	TestEqual(TEXT("Control characters removed"), Reply.Line, FString(TEXT("Hi there")));
	TestEqual(TEXT("Strength clamped"), Reply.Strength, 1.0f);
	TestTrue(TEXT("Applied as a preference"), AutonDialogue::Apply(World, Id, Reply) && Mind(World, Id).GoalBias.Num() == 1 && Mind(World, Id).GoalBias[0].Value <= 0.3f);
	for (const TCHAR* Bad : { TEXT("not json"), TEXT("[]"), TEXT("{\"goal\":\"Auton.Goal.Explore\"}"), TEXT("{\"line\":\"x\",\"goal\":\"Auton.Goal.Fight\"}"),
		TEXT("{\"line\":\"x\",\"goal\":\"quit\"}"), TEXT("{\"line\":\"x\",\"command\":\"exit\"}") })
	{
		TestFalse(FString::Printf(TEXT("Refuses %s"), Bad), AutonDialogue::Validate(Request, Bad, Reply, Error));
		TestFalse(TEXT("Leaves no goal behind"), Reply.Goal.IsValid());
	}
	TestFalse(TEXT("Protected goals cannot be proposed directly either"), World.ProposeGoal(Id, Goal_Fight, 0.5f, 60.0f));
	TestFalse(TEXT("Works without a model"), AutonDialogue::MakeFallbackLine(World, Id, 0).IsEmpty());
	for (const TCHAR* Good : { TEXT("http://127.0.0.1:8080/v1"), TEXT("http://localhost/x"), TEXT("http://[::1]:99/") }) { TestTrue(Good, FAutonLoopbackProvider::IsLoopbackUrl(Good)); }
	for (const TCHAR* Bad : { TEXT("http://example.com/"), TEXT("http://127.0.0.1.example.com/"), TEXT("http://127.0.0.1@example.com/"), TEXT("ftp://localhost/"), TEXT("http://example.com\\@localhost/") }) { TestFalse(Bad, FAutonLoopbackProvider::IsLoopbackUrl(Bad)); }
	return true;
}

AUTON_TEST(FAutonSensesTest, "Senses.Evaluation")
bool FAutonSensesTest::RunTest(const FString&)
{
	auto Sight = [](TFunctionRef<void(FAutonSightInput&)> Change) { FAutonSightInput Input; Input.Distance = 1000.0f; Change(Input); return AutonSenses::EvaluateSight(Input); };
	const float Clear = Sight([](FAutonSightInput&) {});
	TestTrue(TEXT("Clear view"), Clear > 0.7f);
	TestTrue(TEXT("Distance"), Sight([](FAutonSightInput& In) { In.Distance = 2300.0f; }) < Clear);
	TestTrue(TEXT("Darkness"), Sight([](FAutonSightInput& In) { In.Illumination = 0.02f; }) < 0.25f);
	TestTrue(TEXT("Partial cover"), Sight([](FAutonSightInput& In) { In.Exposure = 0.2f; }) < 0.6f * Clear);
	TestTrue(TEXT("Movement at the edge"), Sight([](FAutonSightInput& In) { In.Angle = 75.0f; In.TargetSpeed = 400.0f; }) > 1.3f * Sight([](FAutonSightInput& In) { In.Angle = 75.0f; }));
	TestEqual(TEXT("Behind"), Sight([](FAutonSightInput& In) { In.Angle = 120.0f; }), 0.0f);
	TestTrue(TEXT("Walls muffle"), AutonSenses::EvaluateHearing(1000, 3000, 1, 0, 0) > AutonSenses::EvaluateHearing(1000, 3000, 1, 1, 0));
	TestEqual(TEXT("Three walls silence"), AutonSenses::EvaluateHearing(1000, 3000, 1, 3, 0), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutonBenchmark, "AutonomousAI.Benchmark.Population", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::PerfFilter)
bool FAutonBenchmark::RunTest(const FString&)
{
	for (const int32 People : { 1000, 10000 })
	{
		for (const bool bParallel : { false, true })
		{
			FAutonWorld World;
			World.Settings.bParallel = bParallel;
			AutonScenarios::BuildRegion(World, People, 1);
			World.Settings.MaxThinksPerStep = 64;
			for (int32 Step = 0; Step < 200; ++Step) { World.Step(1.0); }
			TArray<double> Times;
			int64 Thinks = 0, Nodes = 0;
			for (int32 Step = 0; Step < 600; ++Step)
			{
				const double Start = FPlatformTime::Seconds();
				World.Step(1.0);
				Times.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				Thinks += World.LastStep.Thinks;
				Nodes += World.LastStep.PlannerNodes;
			}
			Times.Sort();
			TArray<uint8> Bytes;
			const double SaveStart = FPlatformTime::Seconds();
			World.Save(Bytes);
			const double SaveMs = (FPlatformTime::Seconds() - SaveStart) * 1000.0;
			const double CopyStart = FPlatformTime::Seconds();
			TFuture<TArray<uint8>> Background = World.SaveAsync();
			const double CopyMs = (FPlatformTime::Seconds() - CopyStart) * 1000.0;
			Background.Wait();
			FAutonWorld Restored;
			FString Error;
			const double LoadStart = FPlatformTime::Seconds();
			TestTrue(TEXT("Loads"), Restored.Load(Bytes, Error));
			const double LoadMs = (FPlatformTime::Seconds() - LoadStart) * 1000.0;
			AddInfo(FString::Printf(TEXT("%d agents, %s: median %.3f ms, p99 %.3f ms, max %.3f ms per step; %.1f thinks and %.0f planner nodes per step; save %.1f MB in %.0f ms, in background %.1f ms on the calling thread, load %.0f ms"),
				People, bParallel ? TEXT("parallel") : TEXT("serial"), Times[300], Times[594], Times.Last(), Thinks / 600.0, Nodes / 600.0, Bytes.Num() / 1048576.0, SaveMs, CopyMs, LoadMs));
			// Generous: catches a complexity regression, not a slow machine.
			TestTrue(TEXT("Median step stays under 20 ms"), Times[300] < 20.0);
		}
	}
	return true;
}
#endif
