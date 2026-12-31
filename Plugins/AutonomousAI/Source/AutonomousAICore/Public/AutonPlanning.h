#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "AutonPlanning.generated.h"

// Symbolic state. A fact the agent does not know is "unknown", which is neither
// zero nor false: ordinary comparisons against it fail.
using FAutonState = TArray<float, TInlineAllocator<80>>;
inline constexpr float AutonUnknown = -TNumericLimits<float>::Max();
inline bool AutonIsKnown(float Value) { return Value != AutonUnknown; }

UENUM(BlueprintType)
enum class EAutonCompare : uint8 { AtLeast, AtMost, Equal, Known, Unknown };

UENUM(BlueprintType)
enum class EAutonEffectOp : uint8 { Set, Add };

UENUM(BlueprintType)
enum class EAutonCurve : uint8 { Linear, Power, Logistic, Inverse };

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonCondition
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag Fact;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") EAutonCompare Compare = EAutonCompare::AtLeast;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Value = 1.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonEffect
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag Fact;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") EAutonEffectOp Op = EAutonEffectOp::Set;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Value = 1.0f;
	// How long the agent holds a completed custom fact such as "worked today".
	// Needs, inventory, money and health have their own owners and ignore this.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="0")) float HoldSeconds = 4.0f * 3600.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonConsideration
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag Fact;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") EAutonCurve Curve = EAutonCurve::Linear;
	// Linear: Slope*x+Offset. Power: Slope*x^Exponent+Offset. Inverse: 1-Power.
	// Logistic: 1/(1+e^(-Slope*(x-Offset))).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Slope = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Exponent = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Offset = 0.0f;
	// 0 ignores this consideration, 1 applies it fully.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Weight = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ScoreWhenUnknown = 0.0f;

	float Evaluate(float Input) const;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonActionDef
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag Tag;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FAutonCondition> Preconditions;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FAutonEffect> Effects;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="0.01")) float Cost = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="0")) float DurationSeconds = 5.0f;
	// Belief predicate that supplies the target, for example Auton.Site.Food.
	// The agent must know such a subject; its travel distance adds to the cost.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag TargetPredicate;
	// Physical impairment below these values makes the action unavailable.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float MinMobility = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float MinManipulation = 0.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonGoalDef
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag Tag;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FAutonCondition> Desired;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FAutonConsideration> Considerations;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Priority = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float MinScore = 0.05f;
	// Optional HTN task tried before GOAP.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag RootTask;
	// Dialogue models and neural policies may bias only goals that allow it.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") bool bAllowExternalBias = false;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonMethodDef
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FName Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FAutonCondition> Preconditions;
	// Each entry is an action, another task, or a goal (solved with GOAP).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FGameplayTag> Subtasks;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonTaskDef
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FGameplayTag Tag;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FAutonMethodDef> Methods;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonDomainDef
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(TitleProperty="Tag")) TArray<FAutonActionDef> Actions;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(TitleProperty="Tag")) TArray<FAutonGoalDef> Goals;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(TitleProperty="Tag")) TArray<FAutonTaskDef> Tasks;

	// Needs, work, trade, danger, assistance and exploration.
	static FAutonDomainDef MakeDefault();
};

struct FAutonPlannerLimits
{
	int32 MaxNodes = 1500;
	int32 MaxPlanLength = 10;
	int32 MaxDepth = 12;
};

struct FAutonPlannerStats
{
	int32 NodesExpanded = 0;
	int32 MethodsTried = 0;
	bool bBudgetExhausted = false;
};

// Per-agent, per-decision costs. Entry < 0 means the action is unavailable.
using FAutonActionCosts = TArray<float, TInlineAllocator<32>>;

// Immutable after Build, so any number of worker threads may read it.
class AUTONOMOUSAICORE_API FAutonDomain
{
public:
	// Returns null and fills OutErrors when the definition is inconsistent.
	static TSharedPtr<const FAutonDomain> Build(const FAutonDomainDef& Def, TArray<FString>& OutErrors);

	int32 FindSymbol(FGameplayTag Tag) const { const int32* Found = Symbols.Find(Tag); return Found ? *Found : INDEX_NONE; }
	int32 FindAction(FGameplayTag Tag) const { const int32* Found = ActionIndex.Find(Tag); return Found ? *Found : INDEX_NONE; }
	int32 FindGoal(FGameplayTag Tag) const { const int32* Found = GoalIndex.Find(Tag); return Found ? *Found : INDEX_NONE; }
	int32 NumSymbols() const { return SymbolNames.Num(); }
	const TArray<FGameplayTag>& GetSymbolNames() const { return SymbolNames; }
	const FAutonDomainDef& GetDef() const { return Def; }

	FAutonState MakeState() const { FAutonState State; State.Init(AutonUnknown, SymbolNames.Num()); return State; }
	void SetFact(FAutonState& State, FGameplayTag Tag, float Value) const { const int32 Index = FindSymbol(Tag); if (Index != INDEX_NONE) { State[Index] = Value; } }
	float GetFact(const FAutonState& State, FGameplayTag Tag) const { const int32 Index = FindSymbol(Tag); return Index == INDEX_NONE ? AutonUnknown : State[Index]; }

	FAutonActionCosts MakeDefaultCosts() const;
	float ScoreGoal(int32 Goal, const FAutonState& State) const;
	bool IsGoalMet(int32 Goal, const FAutonState& State) const { return AllHold(Goals[Goal].Desired, State); }
	bool CanRun(int32 Action, const FAutonState& State) const { return AllHold(Actions[Action].Pre, State); }
	void ApplyEffects(int32 Action, FAutonState& State) const;
	// Would running these actions in order still meet the goal?
	bool IsPlanValid(TConstArrayView<int32> Plan, int32 Goal, const FAutonState& State, const FAutonActionCosts& Costs) const;

	// GOAP: A* over symbolic states. Deterministic for equal input.
	bool PlanGoap(int32 Goal, const FAutonState& Start, const FAutonActionCosts& Costs,
		const FAutonPlannerLimits& Limits, TArray<int32>& OutPlan, FAutonPlannerStats* Stats = nullptr) const;
	// HTN: ordered decomposition with backtracking over methods.
	bool PlanHtn(FGameplayTag Task, const FAutonState& Start, const FAutonActionCosts& Costs,
		const FAutonPlannerLimits& Limits, TArray<int32>& OutPlan, FAutonPlannerStats* Stats = nullptr) const;
	// HTN when the goal names a task and it succeeds, otherwise GOAP.
	bool PlanGoal(int32 Goal, const FAutonState& Start, const FAutonActionCosts& Costs,
		const FAutonPlannerLimits& Limits, TArray<int32>& OutPlan, FAutonPlannerStats* Stats = nullptr) const;

private:
	struct FCond { int32 Symbol; EAutonCompare Compare; float Value; };
	struct FEff { int32 Symbol; EAutonEffectOp Op; float Value; };
	struct FAction { TArray<FCond> Pre; TArray<FEff> Effects; };
	struct FConsider { int32 Symbol; FAutonConsideration Def; };
	struct FGoal { TArray<FCond> Desired; TArray<FConsider> Considerations; int32 MaxMetByOneAction = 1; };
	struct FMethod { TArray<FCond> Pre; };

	static bool Holds(const FCond& Condition, const FAutonState& State);
	static bool AllHold(const TArray<FCond>& Conditions, const FAutonState& State);
	int32 Intern(FGameplayTag Tag);
	bool Decompose(TArray<FGameplayTag>& Agenda, FAutonState State, const FAutonActionCosts& Costs,
		const FAutonPlannerLimits& Limits, int32 Depth, TArray<int32>& Plan, FAutonPlannerStats& Stats) const;

	FAutonDomainDef Def;
	TArray<FGameplayTag> SymbolNames;
	TMap<FGameplayTag, int32> Symbols, ActionIndex, GoalIndex, TaskIndex;
	TArray<FAction> Actions;
	TArray<FGoal> Goals;
	TArray<TArray<FMethod>> Tasks;
};
