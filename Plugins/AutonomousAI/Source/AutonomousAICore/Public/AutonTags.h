#pragma once

#include "NativeGameplayTags.h"

// Every symbol the default domain uses. Games add their own tags; nothing in the
// planners is restricted to this list.
#define AUTON_TAG_LIST(X) \
	X(Need_Hunger, "Auton.Need.Hunger") X(Need_Thirst, "Auton.Need.Thirst") \
	X(Need_Fatigue, "Auton.Need.Fatigue") X(Need_Social, "Auton.Need.Social") \
	X(Emotion_Fear, "Auton.Emotion.Fear") X(Emotion_Anger, "Auton.Emotion.Anger") \
	X(Emotion_Stress, "Auton.Emotion.Stress") X(Emotion_Joy, "Auton.Emotion.Joy") \
	X(Trait_Courage, "Auton.Trait.Courage") X(Trait_Aggression, "Auton.Trait.Aggression") \
	X(Trait_Sociability, "Auton.Trait.Sociability") X(Trait_Diligence, "Auton.Trait.Diligence") \
	X(Trait_Greed, "Auton.Trait.Greed") X(Trait_Empathy, "Auton.Trait.Empathy") \
	X(Trait_Curiosity, "Auton.Trait.Curiosity") \
	X(Self_Health, "Auton.Self.Health") X(Self_Mobility, "Auton.Self.Mobility") \
	X(Self_Manipulation, "Auton.Self.Manipulation") X(Self_Pain, "Auton.Self.Pain") \
	X(Self_Armed, "Auton.Self.Armed") X(Self_Money, "Auton.Self.Money") \
	X(Inv_Food, "Auton.Inv.Food") X(Inv_Water, "Auton.Inv.Water") \
	X(Inv_Medicine, "Auton.Inv.Medicine") X(Inv_Goods, "Auton.Inv.Goods") \
	X(Site_Food, "Auton.Site.Food") X(Site_Water, "Auton.Site.Water") \
	X(Site_Rest, "Auton.Site.Rest") X(Site_Work, "Auton.Site.Work") \
	X(Site_Market, "Auton.Site.Market") X(Site_Medical, "Auton.Site.Medical") \
	X(Site_Shelter, "Auton.Site.Shelter") \
	X(Belief_Hostile, "Auton.Belief.Hostile") X(Belief_Injured, "Auton.Belief.Injured") \
	X(Belief_Seen, "Auton.Belief.Seen") X(Belief_Danger, "Auton.Belief.Danger") \
	X(Belief_Disturbance, "Auton.Belief.Disturbance") X(Belief_Blocked, "Auton.Belief.Blocked") \
	X(Belief_Reputation, "Auton.Belief.Reputation") \
	X(Threat_Level, "Auton.Threat.Level") X(Threat_InReach, "Auton.Threat.InReach") \
	X(Social_Company, "Auton.Social.Company") X(Env_Weather, "Auton.Env.Weather") \
	X(Schedule_Work, "Auton.Schedule.Work") X(Schedule_Sleep, "Auton.Schedule.Sleep") \
	X(Done_Worked, "Auton.Done.Worked") X(Done_Socialized, "Auton.Done.Socialized") \
	X(Done_Investigated, "Auton.Done.Investigated") X(Done_Assisted, "Auton.Done.Assisted") \
	X(Done_Safe, "Auton.Done.Safe") X(Done_Sheltered, "Auton.Done.Sheltered") \
	X(Done_Explored, "Auton.Done.Explored") X(Done_Sold, "Auton.Done.Sold") \
	X(Goal_Eat, "Auton.Goal.Eat") X(Goal_Drink, "Auton.Goal.Drink") X(Goal_Rest, "Auton.Goal.Rest") \
	X(Goal_Heal, "Auton.Goal.Heal") X(Goal_Survive, "Auton.Goal.Survive") \
	X(Goal_Fight, "Auton.Goal.Fight") X(Goal_Assist, "Auton.Goal.Assist") \
	X(Goal_Work, "Auton.Goal.Work") X(Goal_Trade, "Auton.Goal.Trade") \
	X(Goal_Socialize, "Auton.Goal.Socialize") X(Goal_Investigate, "Auton.Goal.Investigate") \
	X(Goal_Shelter, "Auton.Goal.Shelter") X(Goal_Explore, "Auton.Goal.Explore") \
	X(Action_Eat, "Auton.Action.Eat") X(Action_Drink, "Auton.Action.Drink") \
	X(Action_DrinkCarried, "Auton.Action.DrinkCarried") \
	X(Action_BuyFood, "Auton.Action.BuyFood") X(Action_Forage, "Auton.Action.Forage") \
	X(Action_Sleep, "Auton.Action.Sleep") X(Action_Nap, "Auton.Action.Nap") \
	X(Action_BuyMedicine, "Auton.Action.BuyMedicine") X(Action_TreatSelf, "Auton.Action.TreatSelf") \
	X(Action_VisitMedic, "Auton.Action.VisitMedic") X(Action_Flee, "Auton.Action.Flee") \
	X(Action_Surrender, "Auton.Action.Surrender") X(Action_Attack, "Auton.Action.Attack") \
	X(Action_TreatOther, "Auton.Action.TreatOther") X(Action_Work, "Auton.Action.Work") \
	X(Action_SellGoods, "Auton.Action.SellGoods") X(Action_Socialize, "Auton.Action.Socialize") \
	X(Action_Investigate, "Auton.Action.Investigate") X(Action_TakeShelter, "Auton.Action.TakeShelter") \
	X(Action_Explore, "Auton.Action.Explore") X(Action_AskAround, "Auton.Action.AskAround") \
	X(Task_GetFed, "Auton.Task.GetFed") X(Task_ObtainFood, "Auton.Task.ObtainFood") \
	X(Task_EarnMoney, "Auton.Task.EarnMoney") \
	X(Event_Harmed, "Auton.Event.Harmed") X(Event_Helped, "Auton.Event.Helped") \
	X(Event_Threatened, "Auton.Event.Threatened") X(Event_Disturbance, "Auton.Event.Disturbance") \
	X(Event_SawDeath, "Auton.Event.SawDeath") X(Event_Conversation, "Auton.Event.Conversation") \
	X(Event_Trade, "Auton.Event.Trade") X(Event_Success, "Auton.Event.Success") \
	X(Event_Failure, "Auton.Event.Failure") X(Event_Destruction, "Auton.Event.Destruction")

namespace AutonTags
{
#define AUTON_DECLARE(Name, Text) AUTONOMOUSAICORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Name);
	AUTON_TAG_LIST(AUTON_DECLARE)
#undef AUTON_DECLARE
}
