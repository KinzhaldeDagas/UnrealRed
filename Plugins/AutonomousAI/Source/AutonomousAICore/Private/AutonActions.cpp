#include "AutonTags.h"
#include "AutonWorld.h"

using namespace AutonTags;

// What actions really do. A plan is only a prediction made from beliefs.

FAutonSite* FAutonWorld::SiteForAction(const int32 Index)
{
	const FAutonMind& Mind = Data.Minds[Index];
	FAutonSite* Site = FindSite(Mind.Target);
	const int32 Action = Domain->FindAction(Mind.CurrentAction());
	if (!Site || Action == INDEX_NONE) { return nullptr; }
	const bool bHere = FVector::Dist(Site->Location, Data.Agents[Index].Hot.Location) <= Site->Radius + Settings.ReachRadius;
	return bHere && Site->bUsable && Site->Offers.HasTagExact(Domain->GetDef().Actions[Action].TargetPredicate) ? Site : nullptr;
}

// Applies effects on things the agent owns. World-owned consequences are up to handlers.
void FAutonWorld::ApplyOwnEffects(const int32 Index, const FAutonActionDef& Action, const bool bGoodsToo)
{
	FAutonHot& Hot = Data.Agents[Index].Hot;
	FAutonMind& Mind = Data.Minds[Index];
	static const FGameplayTag Inventory = FGameplayTag::RequestGameplayTag(TEXT("Auton.Inv"), false);
	static const FGameplayTag Done = FGameplayTag::RequestGameplayTag(TEXT("Auton.Done"), false);
	static const FGameplayTag Framework = FGameplayTag::RequestGameplayTag(TEXT("Auton"), false);
	for (const FAutonEffect& Effect : Action.Effects)
	{
		auto Apply = [&Effect](float& Value) { Value = FMath::Clamp(Effect.Op == EAutonEffectOp::Set ? Effect.Value : Value + Effect.Value, 0.0f, 1.0f); };
		if (Effect.Fact == Need_Hunger) { Apply(Hot.Needs.Hunger); }
		else if (Effect.Fact == Need_Thirst) { Apply(Hot.Needs.Thirst); }
		else if (Effect.Fact == Need_Fatigue) { Apply(Hot.Needs.Fatigue); }
		else if (Effect.Fact == Need_Social) { Apply(Hot.Needs.Social); }
		else if (Effect.Fact == Self_Health)
		{
			Apply(Hot.Body.Health);
			Hot.Body.Bleeding = 0.0f;
			Hot.Body.Mobility = FMath::Max(Hot.Body.Mobility, 0.8f);
		}
		else if (Effect.Fact == Self_Money) { if (bGoodsToo) { Mind.Money = FMath::Max(0.0f, Effect.Op == EAutonEffectOp::Set ? Effect.Value : Mind.Money + Effect.Value); } }
		else if (Effect.Fact.MatchesTag(Inventory))
		{
			if (bGoodsToo) { Mind.AddItem(Effect.Fact, Effect.Op == EAutonEffectOp::Set ? Effect.Value - Mind.GetItem(Effect.Fact) : Effect.Value); }
		}
		// Completion markers and a game's own facts. Never beliefs about the world:
		// expecting to find food does not mean having found it.
		else if (Effect.Fact.MatchesTag(Done) || !Effect.Fact.MatchesTag(Framework))
		{
			const FAutonHeldFact* Held = Mind.Facts.FindByPredicate([&](const FAutonHeldFact& Fact) { return Fact.Fact == Effect.Fact; });
			const float Value = Effect.Op == EAutonEffectOp::Set || !Held ? Effect.Value : Held->Value + Effect.Value;
			Mind.HoldFact(Effect.Fact, Value, Data.Now + Effect.HoldSeconds);
		}
	}
}

bool FAutonWorld::Perform(const int32 Index)
{
	const int32 ActionIndex = Domain->FindAction(Data.Minds[Index].CurrentAction());
	if (ActionIndex == INDEX_NONE) { return false; }
	const FAutonActionDef& Action = Domain->GetDef().Actions[ActionIndex];
	if (const FActionHandler* Handler = Handlers.Find(Action.Tag)) { return (*Handler)(*this, Index, Action); }
	// Without a handler: carried goods must exist, and a target site must be usable.
	for (const FAutonEffect& Effect : Action.Effects)
	{
		static const FGameplayTag Inventory = FGameplayTag::RequestGameplayTag(TEXT("Auton.Inv"), false);
		if (Effect.Op == EAutonEffectOp::Add && Effect.Value < 0.0f && Effect.Fact.MatchesTag(Inventory) && Data.Minds[Index].GetItem(Effect.Fact) < -Effect.Value) { return false; }
	}
	if (FAutonKnowledge::IsPlace(Action.TargetPredicate) && !SiteForAction(Index)) { return false; }
	ApplyOwnEffects(Index, Action, true);
	return true;
}

void FAutonWorld::RegisterDefaultActions()
{
	// Nothing for sale, or too dear: remember that this place is no use for now.
	auto Useless = [](FAutonWorld& World, const int32 Index)
	{
		FAutonMind& Mind = World.Data.Minds[Index];
		FAutonBelief Belief;
		Belief.Subject = Mind.Target;
		Belief.Predicate = Belief_Blocked;
		Belief.Location = World.Data.Agents[Index].Hot.Location;
		Belief.Time = World.Data.Now;
		Mind.Knowledge.Learn(Belief, World.Data.Now, World.Settings.Memory);
		return false;
	};
	auto Buy = [Useless](const FGameplayTag Item, const float BasePrice) -> FActionHandler
	{
		return [Useless, Item, BasePrice](FAutonWorld& World, const int32 Index, const FAutonActionDef&)
		{
			FAutonMind& Mind = World.Data.Minds[Index];
			FAutonSite* Site = World.SiteForAction(Index);
			if (!Site) { return Useless(World, Index); }
			const float Price = BasePrice * Site->PriceFactor(Item) / 2.0f;
			if (Site->GetStock(Item) < 1.0f || Mind.Money < Price) { return Useless(World, Index); }
			Site->AddStock(Item, -1.0f);
			Site->Money += Price;
			Mind.Money -= Price;
			Mind.AddItem(Item, 1.0f);
			return true;
		};
	};
	RegisterAction(Action_BuyFood, Buy(Inv_Food, 5.0f));
	RegisterAction(Action_BuyMedicine, Buy(Inv_Medicine, 10.0f));
	RegisterAction(Action_SellGoods, [Useless](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		FAutonMind& Mind = World.Data.Minds[Index];
		FAutonSite* Site = World.SiteForAction(Index);
		if (!Site) { return Useless(World, Index); }
		const float Price = 6.0f * Site->PriceFactor(Inv_Goods) / 2.0f;
		if (Mind.GetItem(Inv_Goods) < 1.0f || Site->Money < Price || Site->GetStock(Inv_Goods) >= Site->Capacity) { return Useless(World, Index); }
		Site->AddStock(Inv_Goods, 1.0f);
		Site->Money -= Price;
		Mind.AddItem(Inv_Goods, -1.0f);
		Mind.Money += Price;
		World.ApplyOwnEffects(Index, Action, false);
		return true;
	});
	auto Harvest = [Useless](const FGameplayTag Item, const bool bCarry) -> FActionHandler
	{
		return [Useless, Item, bCarry](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
		{
			FAutonSite* Site = World.SiteForAction(Index);
			if (!Site || Site->GetStock(Item) < 1.0f) { return Useless(World, Index); }
			Site->AddStock(Item, -1.0f);
			if (bCarry) { World.Data.Minds[Index].AddItem(Item, 1.0f); }
			World.ApplyOwnEffects(Index, Action, false);
			return true;
		};
	};
	RegisterAction(Action_Forage, Harvest(Inv_Food, true));
	RegisterAction(Action_Drink, Harvest(Inv_Water, false));

	RegisterAction(Action_Flee, [](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		World.ApplyOwnEffects(Index, Action, false);
		return true;
	});
	RegisterAction(Action_Surrender, [](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		World.Data.Agents[Index].bSurrendered = true;
		World.ApplyOwnEffects(Index, Action, false);
		return true;
	});
	RegisterAction(Action_Attack, [](FAutonWorld& World, const int32 Index, const FAutonActionDef&)
	{
		const FAutonId Target = World.Data.Minds[Index].Target;
		const int32 Victim = World.FindAgent(Target);
		if (Victim == INDEX_NONE || !World.IsHostile(Index, Victim)) { World.Data.Minds[Index].Knowledge.Forget(Target, Belief_Hostile); return false; }
		if (FVector::Dist(World.Data.Agents[Victim].Hot.Location, World.Data.Agents[Index].Hot.Location) > World.Settings.SightRadius * 0.5f) { return false; }
		const FAutonId Attacker = World.Data.Agents[Index].Id;
		const float Damage = 0.25f * World.Data.Agents[Index].Hot.Body.Manipulation;
		if (World.Data.Agents[Victim].Hot.bEmbodied)
		{
			if (!World.OnEmbodiedAttack) { return false; }
			World.OnEmbodiedAttack(Attacker, Target, Damage);
		}
		else { World.Harm(Target, Attacker, Damage); }
		return true;
	});
	RegisterAction(Action_TreatOther, [](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		const FAutonId Target = World.Data.Minds[Index].Target;
		const int32 Patient = World.FindAgent(Target);
		FAutonMind& Mind = World.Data.Minds[Index];
		Mind.Knowledge.Forget(Target, Belief_Injured);
		if (Patient == INDEX_NONE || !World.Data.Agents[Patient].Hot.Body.IsAlive() || Mind.GetItem(Inv_Medicine) < 1.0f
			|| FVector::Dist(World.Data.Agents[Patient].Hot.Location, World.Data.Agents[Index].Hot.Location) > 2.0f * World.Settings.ReachRadius) { return false; }
		FAutonBody& Body = World.Data.Agents[Patient].Hot.Body;
		Body.Health = FMath::Min(Body.Health + 0.5f, 1.0f);
		Body.Mobility = FMath::Max(Body.Mobility, 0.7f);
		Body.Bleeding = 0.0f;
		World.ApplyOwnEffects(Index, Action, true);
		if (World.Data.Agents[Patient].bHasMind)
		{
			const FAutonId Helper = World.Data.Agents[Index].Id;
			World.Data.Minds[Patient].GetRelationship(Helper).Change(0.4f, 0.5f, -0.2f, 0.2f);
			World.Experience(Patient, Event_Helped, Helper, 0.7f, 0.9f);
			FAutonBelief Praise;
			Praise.Subject = Helper;
			Praise.Predicate = Belief_Reputation;
			Praise.Time = World.Data.Now;
			World.Data.Minds[Patient].Knowledge.Learn(Praise, World.Data.Now, World.Settings.Memory);
		}
		return true;
	});
	RegisterAction(Action_Socialize, [](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		const FAutonId Target = World.Data.Minds[Index].Target;
		const int32 Other = World.FindAgent(Target);
		if (Other == INDEX_NONE || !World.Data.Agents[Other].Hot.Body.IsAlive()
			|| FVector::Dist(World.Data.Agents[Other].Hot.Location, World.Data.Agents[Index].Hot.Location) > World.Settings.SightRadius) { World.Data.Minds[Index].Knowledge.Forget(Target, Belief_Seen); return false; }
		World.Converse(World.Data.Agents[Index].Id, Target);
		World.ApplyOwnEffects(Index, Action, false);
		return true;
	});
	RegisterAction(Action_AskAround, [](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		auto CountPlaces = [&World, Index]
		{
			int32 Count = 0;
			for (const FAutonBelief& Belief : World.Data.Minds[Index].Knowledge.Beliefs) { Count += FAutonKnowledge::IsPlace(Belief.Predicate) ? 1 : 0; }
			return Count;
		};
		const FAutonId Target = World.Data.Minds[Index].Target;
		const int32 Other = World.FindAgent(Target);
		if (Other == INDEX_NONE || !World.Data.Agents[Other].Hot.Body.IsAlive()) { World.Data.Minds[Index].Knowledge.Forget(Target, Belief_Seen); return false; }
		const int32 Before = CountPlaces();
		World.Converse(World.Data.Agents[Index].Id, Target);
		// Learning nothing is a failure, or an ignorant group would ask itself forever.
		return CountPlaces() > Before;
	});
	RegisterAction(Action_Investigate, [](FAutonWorld& World, const int32 Index, const FAutonActionDef& Action)
	{
		World.Data.Minds[Index].Knowledge.Forget(World.Data.Minds[Index].Target, Belief_Disturbance);
		World.ApplyOwnEffects(Index, Action, false);
		return true;
	});
}
