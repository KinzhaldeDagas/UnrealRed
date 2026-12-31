#include "AutonPlanning.h"
#include "Hash/CityHash.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

float FAutonConsideration::Evaluate(const float Input) const
{
	if (!AutonIsKnown(Input)) { return FMath::Clamp(ScoreWhenUnknown, 0.0f, 1.0f); }
	float Result = 0.0f;
	switch (Curve)
	{
	case EAutonCurve::Linear: Result = Slope * Input + Offset; break;
	case EAutonCurve::Power: Result = Slope * FMath::Pow(FMath::Max(Input, 0.0f), Exponent) + Offset; break;
	case EAutonCurve::Inverse: Result = 1.0f - (Slope * FMath::Pow(FMath::Max(Input, 0.0f), Exponent) + Offset); break;
	case EAutonCurve::Logistic: Result = 1.0f / (1.0f + FMath::Exp(-Slope * (Input - Offset))); break;
	}
	return FMath::IsFinite(Result) ? FMath::Clamp(Result, 0.0f, 1.0f) : 0.0f;
}

int32 FAutonDomain::Intern(const FGameplayTag Tag)
{
	if (const int32* Found = Symbols.Find(Tag)) { return *Found; }
	const int32 Index = SymbolNames.Add(Tag);
	Symbols.Add(Tag, Index);
	return Index;
}

TSharedPtr<const FAutonDomain> FAutonDomain::Build(const FAutonDomainDef& InDef, TArray<FString>& OutErrors)
{
	const int32 FirstError = OutErrors.Num();
	TSharedRef<FAutonDomain> Domain = MakeShared<FAutonDomain>();
	Domain->Def = InDef;
	auto Conditions = [&](const TArray<FAutonCondition>& In, TArray<FCond>& Out, const FString& Owner)
	{
		for (const FAutonCondition& Condition : In)
		{
			if (!Condition.Fact.IsValid() || !FMath::IsFinite(Condition.Value))
			{
				OutErrors.Add(Owner + TEXT(": condition has no fact or a non-finite value"));
				continue;
			}
			Out.Add({ Domain->Intern(Condition.Fact), Condition.Compare, Condition.Value });
		}
	};
	auto Register = [&](TMap<FGameplayTag, int32>& Map, const FGameplayTag Tag, const int32 Index, const TCHAR* Kind)
	{
		if (!Tag.IsValid()) { OutErrors.Add(FString::Printf(TEXT("%s %d has no tag"), Kind, Index)); }
		else if (Domain->ActionIndex.Contains(Tag) || Domain->GoalIndex.Contains(Tag) || Domain->TaskIndex.Contains(Tag))
		{
			OutErrors.Add(FString::Printf(TEXT("%s is defined twice"), *Tag.ToString()));
		}
		else { Map.Add(Tag, Index); }
	};

	for (int32 Index = 0; Index < InDef.Actions.Num(); ++Index)
	{
		const FAutonActionDef& Source = InDef.Actions[Index];
		Register(Domain->ActionIndex, Source.Tag, Index, TEXT("Action"));
		FAction& Action = Domain->Actions.AddDefaulted_GetRef();
		Conditions(Source.Preconditions, Action.Pre, Source.Tag.ToString());
		// Costs must be positive or A* could loop through free actions.
		if (!(Source.Cost > 0.0f) || !FMath::IsFinite(Source.Cost)) { OutErrors.Add(Source.Tag.ToString() + TEXT(": cost must be positive")); }
		if (Source.Effects.IsEmpty()) { OutErrors.Add(Source.Tag.ToString() + TEXT(": action has no effects")); }
		for (const FAutonEffect& Effect : Source.Effects)
		{
			if (!Effect.Fact.IsValid() || !FMath::IsFinite(Effect.Value)) { OutErrors.Add(Source.Tag.ToString() + TEXT(": invalid effect")); continue; }
			Action.Effects.Add({ Domain->Intern(Effect.Fact), Effect.Op, Effect.Value });
		}
		if (Source.TargetPredicate.IsValid()) { Domain->Intern(Source.TargetPredicate); }
	}
	for (int32 Index = 0; Index < InDef.Goals.Num(); ++Index)
	{
		const FAutonGoalDef& Source = InDef.Goals[Index];
		Register(Domain->GoalIndex, Source.Tag, Index, TEXT("Goal"));
		FGoal& Goal = Domain->Goals.AddDefaulted_GetRef();
		Conditions(Source.Desired, Goal.Desired, Source.Tag.ToString());
		if (Goal.Desired.IsEmpty()) { OutErrors.Add(Source.Tag.ToString() + TEXT(": goal has no desired state")); }
		for (const FAutonConsideration& Consideration : Source.Considerations)
		{
			if (!Consideration.Fact.IsValid()) { OutErrors.Add(Source.Tag.ToString() + TEXT(": consideration has no fact")); continue; }
			Goal.Considerations.Add({ Domain->Intern(Consideration.Fact), Consideration });
		}
		for (const FAction& Action : Domain->Actions)
		{
			int32 Met = 0;
			for (const FCond& Condition : Goal.Desired)
			{
				Met += Action.Effects.ContainsByPredicate([&](const FEff& Effect) { return Effect.Symbol == Condition.Symbol; }) ? 1 : 0;
			}
			Goal.MaxMetByOneAction = FMath::Max(Goal.MaxMetByOneAction, Met);
		}
	}
	for (int32 Index = 0; Index < InDef.Tasks.Num(); ++Index)
	{
		const FAutonTaskDef& Source = InDef.Tasks[Index];
		Register(Domain->TaskIndex, Source.Tag, Index, TEXT("Task"));
		TArray<FMethod>& Methods = Domain->Tasks.AddDefaulted_GetRef();
		if (Source.Methods.IsEmpty()) { OutErrors.Add(Source.Tag.ToString() + TEXT(": task has no methods")); }
		for (const FAutonMethodDef& Method : Source.Methods) { Conditions(Method.Preconditions, Methods.AddDefaulted_GetRef().Pre, Source.Tag.ToString()); }
	}
	for (const FAutonTaskDef& Task : InDef.Tasks)
	{
		for (const FAutonMethodDef& Method : Task.Methods)
		{
			for (const FGameplayTag Subtask : Method.Subtasks)
			{
				if (!Domain->ActionIndex.Contains(Subtask) && !Domain->TaskIndex.Contains(Subtask) && !Domain->GoalIndex.Contains(Subtask))
				{
					OutErrors.Add(FString::Printf(TEXT("%s.%s: unknown subtask %s"), *Task.Tag.ToString(), *Method.Name.ToString(), *Subtask.ToString()));
				}
			}
		}
	}
	for (const FAutonGoalDef& Goal : InDef.Goals)
	{
		if (Goal.RootTask.IsValid() && !Domain->TaskIndex.Contains(Goal.RootTask)) { OutErrors.Add(Goal.Tag.ToString() + TEXT(": unknown root task")); }
	}
	if (OutErrors.Num() != FirstError) { return nullptr; }
	return Domain;
}

FAutonActionCosts FAutonDomain::MakeDefaultCosts() const
{
	FAutonActionCosts Costs;
	for (const FAutonActionDef& Action : Def.Actions) { Costs.Add(Action.Cost); }
	return Costs;
}

bool FAutonDomain::Holds(const FCond& Condition, const FAutonState& State)
{
	const float Value = State[Condition.Symbol];
	if (Condition.Compare == EAutonCompare::Unknown) { return !AutonIsKnown(Value); }
	if (!AutonIsKnown(Value)) { return false; }
	switch (Condition.Compare)
	{
	case EAutonCompare::AtLeast: return Value >= Condition.Value - KINDA_SMALL_NUMBER;
	case EAutonCompare::AtMost: return Value <= Condition.Value + KINDA_SMALL_NUMBER;
	case EAutonCompare::Equal: return FMath::IsNearlyEqual(Value, Condition.Value);
	default: return true;
	}
}

bool FAutonDomain::AllHold(const TArray<FCond>& Conditions, const FAutonState& State)
{
	for (const FCond& Condition : Conditions) { if (!Holds(Condition, State)) { return false; } }
	return true;
}

void FAutonDomain::ApplyEffects(const int32 Action, FAutonState& State) const
{
	for (const FEff& Effect : Actions[Action].Effects)
	{
		float& Value = State[Effect.Symbol];
		Value = Effect.Op == EAutonEffectOp::Set ? Effect.Value : (AutonIsKnown(Value) ? Value : 0.0f) + Effect.Value;
	}
}

float FAutonDomain::ScoreGoal(const int32 GoalIndexIn, const FAutonState& State) const
{
	const FGoal& Goal = Goals[GoalIndexIn];
	if (AllHold(Goal.Desired, State)) { return 0.0f; }
	float LogSum = 0.0f;
	float WeightSum = 0.0f;
	for (const FConsider& Consider : Goal.Considerations)
	{
		const float Value = Consider.Def.Evaluate(State[Consider.Symbol]);
		if (Consider.Def.Weight <= 0.0f) { continue; }
		if (Value <= 0.0f && Consider.Def.Weight >= 1.0f) { return 0.0f; }
		LogSum += Consider.Def.Weight * FMath::Loge(FMath::Max(Value, 0.001f));
		WeightSum += Consider.Def.Weight;
	}
	// Weighted geometric mean: more considerations do not by themselves lower a score.
	const float Score = WeightSum > 0.0f ? FMath::Exp(LogSum / WeightSum) : 1.0f;
	return Score * Def.Goals[GoalIndexIn].Priority;
}

bool FAutonDomain::IsPlanValid(TConstArrayView<int32> Plan, const int32 Goal, const FAutonState& State, const FAutonActionCosts& Costs) const
{
	FAutonState Simulated = State;
	for (const int32 Action : Plan)
	{
		if (!Actions.IsValidIndex(Action) || Costs[Action] < 0.0f || !CanRun(Action, Simulated)) { return false; }
		ApplyEffects(Action, Simulated);
	}
	return AllHold(Goals[Goal].Desired, Simulated);
}

bool FAutonDomain::PlanGoap(const int32 GoalIndexIn, const FAutonState& Start, const FAutonActionCosts& Costs,
	const FAutonPlannerLimits& Limits, TArray<int32>& OutPlan, FAutonPlannerStats* OutStats) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_PlanGoap);
	OutPlan.Reset();
	const FGoal& Goal = Goals[GoalIndexIn];
	FAutonPlannerStats LocalStats;
	FAutonPlannerStats& Stats = OutStats ? *OutStats : LocalStats;

	float CheapestAction = TNumericLimits<float>::Max();
	for (const float Cost : Costs) { if (Cost >= 0.0f) { CheapestAction = FMath::Min(CheapestAction, Cost); } }
	if (AllHold(Goal.Desired, Start)) { return true; }
	if (CheapestAction == TNumericLimits<float>::Max()) { return false; }
	// Admissible: no action is cheaper, and none can satisfy more conditions at once.
	const float UnmetCost = CheapestAction / Goal.MaxMetByOneAction;
	auto Estimate = [&](const FAutonState& State)
	{
		int32 Unmet = 0;
		for (const FCond& Condition : Goal.Desired) { Unmet += Holds(Condition, State) ? 0 : 1; }
		return Unmet * UnmetCost;
	};
	auto HashState = [](const FAutonState& State) { return CityHash64(reinterpret_cast<const char*>(State.GetData()), State.Num() * sizeof(float)); };

	struct FNode { FAutonState State; float Cost; int32 Parent; int32 Action; int32 Length; };
	struct FOpen { float Total; int32 Node; bool operator<(const FOpen& Other) const { return Total != Other.Total ? Total < Other.Total : Node < Other.Node; } };
	TArray<FNode> Nodes;
	TArray<FOpen> Open;
	TMultiMap<uint64, int32> Best;
	Nodes.Reserve(64);
	Nodes.Add({ Start, 0.0f, INDEX_NONE, INDEX_NONE, 0 });
	Best.Add(HashState(Start), 0);
	Open.HeapPush({ Estimate(Start), 0 });

	while (!Open.IsEmpty())
	{
		FOpen Current;
		Open.HeapPop(Current, EAllowShrinking::No);
		{
			const FNode& Node = Nodes[Current.Node];
			if (AllHold(Goal.Desired, Node.State))
			{
				for (int32 Index = Current.Node; Nodes[Index].Parent != INDEX_NONE; Index = Nodes[Index].Parent) { OutPlan.Insert(Nodes[Index].Action, 0); }
				return true;
			}
			if (Node.Length >= Limits.MaxPlanLength) { continue; }
		}
		if (++Stats.NodesExpanded > Limits.MaxNodes) { Stats.bBudgetExhausted = true; return false; }
		for (int32 Action = 0; Action < Actions.Num(); ++Action)
		{
			if (Costs[Action] < 0.0f || !CanRun(Action, Nodes[Current.Node].State)) { continue; }
			FAutonState Next = Nodes[Current.Node].State;
			ApplyEffects(Action, Next);
			const float NextCost = Nodes[Current.Node].Cost + Costs[Action];
			const int32 NextLength = Nodes[Current.Node].Length + 1;
			const uint64 Hash = HashState(Next);
			bool bDominated = false;
			for (auto It = Best.CreateKeyIterator(Hash); It; ++It)
			{
				const FNode& Seen = Nodes[It.Value()];
				// Keep a dearer but shorter route: the length limit may need it.
				if (Seen.State == Next && Seen.Cost <= NextCost && Seen.Length <= NextLength) { bDominated = true; break; }
			}
			if (bDominated) { continue; }
			const float Total = NextCost + Estimate(Next);
			const int32 NodeIndex = Nodes.Add({ MoveTemp(Next), NextCost, Current.Node, Action, NextLength });
			Best.Add(Hash, NodeIndex);
			Open.HeapPush({ Total, NodeIndex });
		}
	}
	return false;
}

bool FAutonDomain::Decompose(TArray<FGameplayTag>& Agenda, FAutonState State, const FAutonActionCosts& Costs,
	const FAutonPlannerLimits& Limits, const int32 Depth, TArray<int32>& Plan, FAutonPlannerStats& Stats) const
{
	if (Agenda.IsEmpty()) { return true; }
	if (Depth > Limits.MaxDepth * Limits.MaxPlanLength || Plan.Num() > Limits.MaxPlanLength || Stats.MethodsTried > Limits.MaxNodes)
	{
		Stats.bBudgetExhausted = true;
		return false;
	}
	const FGameplayTag Current = Agenda.Pop(EAllowShrinking::No);
	const int32 PlanSize = Plan.Num();
	bool bSolved = false;
	if (const int32* Action = ActionIndex.Find(Current))
	{
		if (Costs[*Action] >= 0.0f && CanRun(*Action, State) && PlanSize < Limits.MaxPlanLength)
		{
			ApplyEffects(*Action, State);
			Plan.Add(*Action);
			bSolved = Decompose(Agenda, State, Costs, Limits, Depth + 1, Plan, Stats);
		}
	}
	else if (const int32* Goal = GoalIndex.Find(Current))
	{
		TArray<int32> SubPlan;
		if (PlanGoap(*Goal, State, Costs, Limits, SubPlan, &Stats) && PlanSize + SubPlan.Num() <= Limits.MaxPlanLength)
		{
			for (const int32 Step : SubPlan) { ApplyEffects(Step, State); }
			Plan.Append(SubPlan);
			bSolved = Decompose(Agenda, State, Costs, Limits, Depth + 1, Plan, Stats);
		}
	}
	else if (const int32* Task = TaskIndex.Find(Current))
	{
		const FAutonTaskDef& Source = Def.Tasks[*Task];
		for (int32 Method = 0; Method < Source.Methods.Num() && !bSolved; ++Method)
		{
			++Stats.MethodsTried;
			if (!AllHold(Tasks[*Task][Method].Pre, State)) { continue; }
			TArray<FGameplayTag> Next = Agenda;
			for (int32 Index = Source.Methods[Method].Subtasks.Num() - 1; Index >= 0; --Index) { Next.Add(Source.Methods[Method].Subtasks[Index]); }
			bSolved = Decompose(Next, State, Costs, Limits, Depth + 1, Plan, Stats);
			if (!bSolved) { Plan.SetNum(PlanSize); }
		}
	}
	if (!bSolved) { Plan.SetNum(PlanSize); Agenda.Add(Current); }
	return bSolved;
}

bool FAutonDomain::PlanHtn(const FGameplayTag Task, const FAutonState& Start, const FAutonActionCosts& Costs,
	const FAutonPlannerLimits& Limits, TArray<int32>& OutPlan, FAutonPlannerStats* OutStats) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Auton_PlanHtn);
	OutPlan.Reset();
	FAutonPlannerStats LocalStats;
	TArray<FGameplayTag> Agenda{ Task };
	return Decompose(Agenda, Start, Costs, Limits, 0, OutPlan, OutStats ? *OutStats : LocalStats);
}

bool FAutonDomain::PlanGoal(const int32 Goal, const FAutonState& Start, const FAutonActionCosts& Costs,
	const FAutonPlannerLimits& Limits, TArray<int32>& OutPlan, FAutonPlannerStats* Stats) const
{
	const FGameplayTag RootTask = Def.Goals[Goal].RootTask;
	// A decomposition must also reach the goal, or the agent would repeat it forever.
	if (RootTask.IsValid() && PlanHtn(RootTask, Start, Costs, Limits, OutPlan, Stats) && IsPlanValid(OutPlan, Goal, Start, Costs)) { return true; }
	return PlanGoap(Goal, Start, Costs, Limits, OutPlan, Stats);
}
