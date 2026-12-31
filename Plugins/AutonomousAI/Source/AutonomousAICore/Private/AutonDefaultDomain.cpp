#include "AutonPlanning.h"
#include "AutonTags.h"

using namespace AutonTags;

namespace
{
	FAutonCondition If(const FGameplayTag Fact, const EAutonCompare Compare, const float Value = 1.0f)
	{
		FAutonCondition Out; Out.Fact = Fact; Out.Compare = Compare; Out.Value = Value; return Out;
	}
	FAutonCondition Min(const FGameplayTag Fact, const float Value = 1.0f) { return If(Fact, EAutonCompare::AtLeast, Value); }
	FAutonCondition Max(const FGameplayTag Fact, const float Value) { return If(Fact, EAutonCompare::AtMost, Value); }
	FAutonEffect Set(const FGameplayTag Fact, const float Value = 1.0f)
	{
		FAutonEffect Out; Out.Fact = Fact; Out.Op = EAutonEffectOp::Set; Out.Value = Value; return Out;
	}
	FAutonEffect Add(const FGameplayTag Fact, const float Value) { FAutonEffect Out = Set(Fact, Value); Out.Op = EAutonEffectOp::Add; return Out; }
	FAutonEffect Brief(const FGameplayTag Fact) { FAutonEffect Out = Set(Fact); Out.HoldSeconds = 60.0f; return Out; }
	FAutonConsideration Rise(const FGameplayTag Fact, const float Exponent = 1.0f, const float Weight = 1.0f)
	{
		FAutonConsideration Out; Out.Fact = Fact; Out.Curve = EAutonCurve::Power; Out.Exponent = Exponent; Out.Weight = Weight; return Out;
	}
	FAutonConsideration Fall(const FGameplayTag Fact, const float Exponent = 1.0f, const float Weight = 1.0f)
	{
		FAutonConsideration Out = Rise(Fact, Exponent, Weight); Out.Curve = EAutonCurve::Inverse; Out.ScoreWhenUnknown = 1.0f; return Out;
	}
	// Maps 0..1 to From..To: a preference, never a veto.
	FAutonConsideration Lean(const FGameplayTag Fact, const float From, const float To, const float Weight = 0.5f)
	{
		FAutonConsideration Out; Out.Fact = Fact; Out.Offset = From; Out.Slope = To - From; Out.Weight = Weight; Out.ScoreWhenUnknown = From; return Out;
	}

	struct FMake
	{
		FAutonDomainDef Def;
		FAutonActionDef& Action(const FGameplayTag Tag, const float Cost, const float Seconds, const FGameplayTag Target,
			TArray<FAutonCondition> Pre, TArray<FAutonEffect> Effects, const float Mobility = 0.0f, const float Hands = 0.0f)
		{
			FAutonActionDef& Out = Def.Actions.AddDefaulted_GetRef();
			Out.Tag = Tag; Out.Cost = Cost; Out.DurationSeconds = Seconds; Out.TargetPredicate = Target;
			Out.Preconditions = MoveTemp(Pre); Out.Effects = MoveTemp(Effects); Out.MinMobility = Mobility; Out.MinManipulation = Hands;
			return Out;
		}
		FAutonGoalDef& Goal(const FGameplayTag Tag, const float Priority, TArray<FAutonCondition> Desired, TArray<FAutonConsideration> Why, const bool bBias = false)
		{
			FAutonGoalDef& Out = Def.Goals.AddDefaulted_GetRef();
			Out.Tag = Tag; Out.Priority = Priority; Out.Desired = MoveTemp(Desired); Out.Considerations = MoveTemp(Why); Out.bAllowExternalBias = bBias;
			return Out;
		}
	};
	FAutonMethodDef Method(const TCHAR* Name, TArray<FAutonCondition> Pre, TArray<FGameplayTag> Subtasks)
	{
		FAutonMethodDef Out; Out.Name = Name; Out.Preconditions = MoveTemp(Pre); Out.Subtasks = MoveTemp(Subtasks); return Out;
	}
}

FAutonDomainDef FAutonDomainDef::MakeDefault()
{
	FMake Make;
	const FGameplayTag None;

	// Food can be bought with money, foraged without it, or found out about first.
	Make.Action(Action_Eat, 0.5f, 600, None, { Min(Inv_Food) }, { Add(Inv_Food, -1), Set(Need_Hunger, 0) }, 0, 0.2f);
	Make.Action(Action_BuyFood, 1, 60, Site_Market, { Min(Site_Market, 0.1f), Min(Self_Money, 5) }, { Add(Self_Money, -5), Add(Inv_Food, 1) }, 0.1f, 0.2f);
	Make.Action(Action_Forage, 5, 1800, Site_Food, { Min(Site_Food, 0.1f) }, { Add(Inv_Food, 1), Add(Need_Fatigue, 0.05f) }, 0.4f, 0.4f);
	Make.Action(Action_Drink, 0.5f, 60, Site_Water, { Min(Site_Water, 0.1f) }, { Set(Need_Thirst, 0) }, 0.1f);
	Make.Action(Action_DrinkCarried, 0.3f, 30, None, { Min(Inv_Water) }, { Add(Inv_Water, -1), Set(Need_Thirst, 0) }, 0, 0.2f);
	Make.Action(Action_Sleep, 1, 7 * 3600, Site_Rest, { Min(Site_Rest, 0.1f) }, { Set(Need_Fatigue, 0) }, 0.1f);
	Make.Action(Action_Nap, 6, 2 * 3600, None, {}, { Set(Need_Fatigue, 0.3f) });
	Make.Action(Action_BuyMedicine, 1, 60, Site_Market, { Min(Site_Market, 0.1f), Min(Self_Money, 10) }, { Add(Self_Money, -10), Add(Inv_Medicine, 1) }, 0.1f, 0.2f);
	Make.Action(Action_TreatSelf, 1, 300, None, { Min(Inv_Medicine) }, { Add(Inv_Medicine, -1), Set(Self_Health, 1) }, 0, 0.5f);
	Make.Action(Action_VisitMedic, 2, 1800, Site_Medical, { Min(Site_Medical, 0.1f) }, { Set(Self_Health, 1) }, 0.1f);
	// Getting away makes the agent safe but does not remove the enemy, so only
	// an attack can satisfy the wish to fight.
	Make.Action(Action_Flee, 1, 5, None, { Min(Threat_Level, 0.05f) }, { Brief(Done_Safe) }, 0.3f);
	Make.Action(Action_Surrender, 4, 10, Belief_Hostile, { Min(Threat_InReach) }, { Brief(Done_Safe) });
	Make.Action(Action_Attack, 2, 3, Belief_Hostile, { Min(Self_Armed), Min(Threat_Level, 0.05f) }, { Set(Threat_Level, 0), Brief(Done_Safe) }, 0.2f, 0.6f);
	Make.Action(Action_TreatOther, 1, 300, Belief_Injured, { Min(Belief_Injured, 0.1f), Min(Inv_Medicine) }, { Add(Inv_Medicine, -1), Brief(Done_Assisted) }, 0.3f, 0.6f);
	Make.Action(Action_Work, 1, 2 * 3600, Site_Work, { Min(Site_Work, 0.1f) }, { Set(Done_Worked), Add(Inv_Goods, 2), Add(Need_Fatigue, 0.1f) }, 0.3f, 0.5f);
	Make.Action(Action_SellGoods, 1, 120, Site_Market, { Min(Site_Market, 0.1f), Min(Inv_Goods) }, { Add(Inv_Goods, -1), Add(Self_Money, 6), Set(Done_Sold) }, 0.1f, 0.2f);
	Make.Action(Action_Socialize, 1, 600, Belief_Seen, { Min(Social_Company) }, { Set(Need_Social, 0), Set(Done_Socialized) });
	Make.Action(Action_Investigate, 1, 30, Belief_Disturbance, { Min(Belief_Disturbance, 0.1f) }, { Brief(Done_Investigated), Set(Belief_Disturbance, 0) }, 0.3f);
	Make.Action(Action_TakeShelter, 1, 1800, Site_Shelter, { Min(Site_Shelter, 0.1f) }, { Set(Done_Sheltered) }, 0.1f);
	// The two ways out of ignorance. Asking is cheaper but needs somebody to ask.
	const TArray<FAutonEffect> Discover{ Set(Done_Explored), Set(Site_Food), Set(Site_Water), Set(Site_Market), Set(Site_Rest), Set(Site_Medical), Set(Site_Shelter), Set(Site_Work) };
	Make.Action(Action_AskAround, 4, 60, Belief_Seen, { Min(Social_Company) }, Discover);
	Make.Action(Action_Explore, 12, 60, None, {}, Discover, 0.3f);

	Make.Goal(Goal_Survive, 3, { Min(Done_Safe) }, { Rise(Threat_Level, 0.7f), Lean(Emotion_Fear, 0.35f, 1), Lean(Trait_Courage, 1, 0.35f), Lean(Self_Health, 1, 0.5f) });
	Make.Goal(Goal_Fight, 3, { Max(Threat_Level, 0.02f) }, { Rise(Threat_Level, 0.7f), Rise(Self_Armed), Lean(Trait_Courage, 0.1f, 1), Lean(Trait_Aggression, 0.4f, 1), Lean(Self_Health, 0.1f, 1), Lean(Emotion_Anger, 0.6f, 1) });
	Make.Goal(Goal_Drink, 1.6f, { Max(Need_Thirst, 0.3f) }, { Rise(Need_Thirst, 2) });
	FAutonGoalDef& Eat = Make.Goal(Goal_Eat, 1.5f, { Max(Need_Hunger, 0.3f) }, { Rise(Need_Hunger, 2) });
	Eat.RootTask = Task_GetFed;
	Make.Goal(Goal_Rest, 1.4f, { Max(Need_Fatigue, 0.35f) }, { Rise(Need_Fatigue, 1.5f), Lean(Schedule_Sleep, 0.4f, 1, 1) });
	Make.Goal(Goal_Heal, 1.8f, { Min(Self_Health, 0.8f) }, { Fall(Self_Health, 1.5f) });
	Make.Goal(Goal_Assist, 1.5f, { Min(Done_Assisted) }, { Rise(Belief_Injured, 0.5f), Rise(Trait_Empathy) });
	Make.Goal(Goal_Work, 0.8f, { Min(Done_Worked) }, { Rise(Schedule_Work), Lean(Trait_Diligence, 0.4f, 1), Fall(Need_Fatigue, 2) });
	Make.Goal(Goal_Trade, 0.6f, { Min(Done_Sold) }, { Rise(Inv_Goods), Lean(Trait_Greed, 0.4f, 1), Lean(Schedule_Sleep, 1, 0.2f) });
	Make.Goal(Goal_Shelter, 1.0f, { Min(Done_Sheltered) }, { Rise(Env_Weather, 1.5f) });
	Make.Goal(Goal_Investigate, 0.9f, { Min(Done_Investigated) }, { Rise(Belief_Disturbance, 0.5f), Lean(Trait_Curiosity, 0.1f, 1), Lean(Trait_Courage, 0.5f, 1) }, true);
	Make.Goal(Goal_Socialize, 0.7f, { Max(Need_Social, 0.3f) }, { Rise(Need_Social, 1.5f), Lean(Trait_Sociability, 0.3f, 1) }, true);
	Make.Goal(Goal_Explore, 0.25f, { Min(Done_Explored) }, { Lean(Trait_Curiosity, 0.2f, 1, 1), Fall(Need_Fatigue, 1) }, true);

	FAutonTaskDef& Fed = Make.Def.Tasks.AddDefaulted_GetRef();
	Fed.Tag = Task_GetFed;
	Fed.Methods = { Method(TEXT("EatCarried"), { Min(Inv_Food) }, { Action_Eat }), Method(TEXT("ObtainThenEat"), {}, { Task_ObtainFood, Action_Eat }) };
	FAutonTaskDef& Obtain = Make.Def.Tasks.AddDefaulted_GetRef();
	Obtain.Tag = Task_ObtainFood;
	Obtain.Methods = {
		Method(TEXT("Buy"), { Min(Site_Market, 0.1f), Min(Self_Money, 5) }, { Action_BuyFood }),
		Method(TEXT("EarnThenBuy"), { Min(Site_Market, 0.1f), Min(Inv_Goods) }, { Task_EarnMoney, Action_BuyFood }),
		Method(TEXT("Forage"), { Min(Site_Food, 0.1f) }, { Action_Forage }) };
	FAutonTaskDef& Earn = Make.Def.Tasks.AddDefaulted_GetRef();
	Earn.Tag = Task_EarnMoney;
	Earn.Methods = { Method(TEXT("SellCarried"), { Min(Inv_Goods) }, { Action_SellGoods }), Method(TEXT("WorkThenSell"), {}, { Action_Work, Action_SellGoods }) };
	return MoveTemp(Make.Def);
}
