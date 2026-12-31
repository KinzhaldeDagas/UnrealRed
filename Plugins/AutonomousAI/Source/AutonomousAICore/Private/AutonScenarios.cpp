#include "AutonScenarios.h"
#include "AutonTags.h"

using namespace AutonTags;

namespace
{
	FAutonStack Stack(const FGameplayTag Item, const float Amount) { FAutonStack Out; Out.Item = Item; Out.Amount = Amount; return Out; }
	FAutonScheduleEntry Hours(const FGameplayTag Fact, const float Start, const float End) { FAutonScheduleEntry Out; Out.Fact = Fact; Out.StartHour = Start; Out.EndHour = End; return Out; }
}

FAutonMind AutonScenarios::MakeMind(const int32 Seed, const float Variation)
{
	FRandomStream Random(Seed);
	FAutonMind Mind;
	Mind.Seed = Seed;
	FAutonPersonality& P = Mind.Personality;
	for (float* Trait : { &P.Courage, &P.Aggression, &P.Sociability, &P.Diligence, &P.Greed, &P.Empathy, &P.Curiosity }) { *Trait = FMath::Clamp(*Trait + Random.FRandRange(-Variation, Variation), 0.0f, 1.0f); }
	const float Shift = Random.FRandRange(-1.0f, 1.0f);
	Mind.Schedule = { Hours(Schedule_Work, 8.0f + Shift, 17.0f + Shift), Hours(Schedule_Sleep, 22.0f + Shift, 6.0f + Shift) };
	Mind.Money = Random.FRandRange(10.0f, 40.0f);
	Mind.Inventory = { Stack(Inv_Food, 1.0f) };
	return Mind;
}

FAutonId AutonScenarios::AddPerson(FAutonWorld& World, const FString& Name, const FVector& Location, const FName Faction, const int32 Seed, const bool bArmed)
{
	FAutonAgent Agent;
	Agent.Name = Name;
	Agent.Faction = Faction;
	Agent.Occupation = bArmed ? TEXT("Guard") : TEXT("Miner");
	Agent.bArmed = bArmed;
	Agent.Hot.Location = Location;
	FRandomStream Random(Seed + 1);
	Agent.Hot.Needs = { Random.FRandRange(0.1f, 0.5f), Random.FRandRange(0.1f, 0.5f), Random.FRandRange(0.0f, 0.4f), Random.FRandRange(0.1f, 0.6f) };
	return World.AddAgent(MoveTemp(Agent), MakeMind(Seed));
}

void AutonScenarios::MakeLocal(FAutonWorld& World, const FAutonId Agent)
{
	const int32 Index = World.FindAgent(Agent);
	if (Index == INDEX_NONE) { return; }
	const FName Region = World.FindRegion(World.Data.Agents[Index].Hot.Location);
	for (const FAutonSite& Site : World.Data.Sites)
	{
		if (Site.Region != Region) { continue; }
		for (const FGameplayTag Offer : Site.Offers)
		{
			FAutonBelief Belief;
			Belief.Subject = Site.Id;
			Belief.Predicate = Offer;
			Belief.Location = Site.Location;
			Belief.Time = World.Data.Now;
			World.Tell(Agent, Belief);
		}
	}
}

AutonScenarios::FTown AutonScenarios::AddTown(FAutonWorld& World, const FVector& Center, const FName Region, const float Supply)
{
	FAutonRegion Area;
	Area.Name = Region;
	Area.Bounds = FBox(Center - FVector(20000, 20000, 5000), Center + FVector(20000, 20000, 5000));
	World.Data.Regions.Add(Area);
	auto Add = [&](const TCHAR* Name, const FVector& Offset, TArray<FGameplayTag> Offers, TArray<FAutonStack> Stock, TArray<FAutonStack> Regrowth)
	{
		FAutonSite Site;
		Site.Name = Name;
		Site.Region = Region;
		Site.Location = Center + Offset;
		for (const FGameplayTag Offer : Offers) { Site.Offers.AddTag(Offer); }
		Site.Capacity = 60.0f * Supply;
		Site.Money = 2000.0f * Supply;
		Site.Stock = MoveTemp(Stock);
		Site.RegrowthPerHour = MoveTemp(Regrowth);
		return World.AddSite(MoveTemp(Site));
	};
	FTown Town;
	// Goods leave the market with the supply shuttle, which also brings food.
	Town.Market = Add(TEXT("Market"), FVector(3000, 0, 0), { Site_Market }, { Stack(Inv_Food, 40 * Supply), Stack(Inv_Medicine, 10 * Supply) }, { Stack(Inv_Food, 2 * Supply), Stack(Inv_Medicine, 0.3f * Supply), Stack(Inv_Goods, -4 * Supply) });
	Town.Well = Add(TEXT("Well"), FVector(0, 2500, 0), { Site_Water }, { Stack(Inv_Water, 60 * Supply) }, { Stack(Inv_Water, 20 * Supply) });
	Town.Farm = Add(TEXT("Farm"), FVector(-9000, 3000, 0), { Site_Food }, { Stack(Inv_Food, 20 * Supply) }, { Stack(Inv_Food, 1.5f * Supply) });
	Town.Bunks = Add(TEXT("Bunks"), FVector(-2500, -2000, 0), { Site_Rest, Site_Shelter }, {}, {});
	Town.Mine = Add(TEXT("Mine"), FVector(8000, 6000, 0), { Site_Work }, {}, {});
	Town.Clinic = Add(TEXT("Clinic"), FVector(1500, -3500, 0), { Site_Medical }, {}, {});
	return Town;
}

AutonScenarios::FTown AutonScenarios::BuildSettlement(FAutonWorld& World, const int32 People, const int32 Seed)
{
	const FTown Town = AddTown(World, FVector::ZeroVector, TEXT("Settlement"), FMath::Max(People / 20.0f, 0.5f));
	FRandomStream Random(Seed);
	for (int32 Index = 0; Index < People; ++Index)
	{
		const FVector Location(Random.FRandRange(-4000.0f, 4000.0f), Random.FRandRange(-4000.0f, 4000.0f), 0.0);
		MakeLocal(World, AddPerson(World, FString::Printf(TEXT("Miner %d"), Index + 1), Location, TEXT("Miners"), Seed * 1000 + Index + 1));
	}
	return Town;
}

void AutonScenarios::BuildRegion(FAutonWorld& World, const int32 People, const int32 Seed)
{
	constexpr int32 PerTown = 100;
	const int32 Towns = FMath::DivideAndRoundUp(People, PerTown);
	const int32 Side = FMath::CeilToInt32(FMath::Sqrt(static_cast<float>(Towns)));
	FRandomStream Random(Seed);
	for (int32 Town = 0; Town < Towns; ++Town)
	{
		const FVector Center((Town % Side) * 50000.0, (Town / Side) * 50000.0, 0.0);
		AddTown(World, Center, FName(TEXT("Town"), Town + 1), PerTown / 20.0f);
		for (int32 Person = Town * PerTown; Person < FMath::Min((Town + 1) * PerTown, People); ++Person)
		{
			const FVector Location = Center + FVector(Random.FRandRange(-8000.0f, 8000.0f), Random.FRandRange(-8000.0f, 8000.0f), 0.0);
			MakeLocal(World, AddPerson(World, FString::Printf(TEXT("Person %d"), Person + 1), Location, TEXT("Miners"), Seed * 1000 + Person + 1));
		}
	}
}

void AutonScenarios::BuildUprising(FAutonWorld& World, const int32 Seed)
{
	const FTown Town = BuildSettlement(World, 12, Seed);
	World.SetStanding(TEXT("Miners"), TEXT("Guards"), -0.8f);
	const FVector Mine = World.FindSite(Town.Mine)->Location;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FAutonId Guard = AddPerson(World, FString::Printf(TEXT("Guard %d"), Index + 1), Mine + FVector(Index * 200.0, 1500.0, 0.0), TEXT("Guards"), Seed * 1000 + 500 + Index, true);
		const int32 GuardIndex = World.FindAgent(Guard);
		World.Data.Minds[GuardIndex].Personality.Courage = 0.8f;
		World.Data.Minds[GuardIndex].Personality.Aggression = 0.7f;
		MakeLocal(World, Guard);
	}
	// Half of the miners took tools that make passable weapons.
	for (int32 Index = 0; Index < 12; Index += 2) { World.Data.Agents[Index].bArmed = true; World.Data.Agents[Index].Hot.Location = Mine + FVector(Index * 150.0, 0.0, 0.0); }
}
