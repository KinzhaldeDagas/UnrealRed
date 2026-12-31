#pragma once

#include "AutonWorld.h"

// Small worlds that show one kind of behaviour each. Used by the console
// commands, the functional tests and the benchmark. Repeatable for a seed.
namespace AutonScenarios
{
	struct FTown { FAutonId Market = 0, Well = 0, Farm = 0, Bunks = 0, Mine = 0, Clinic = 0, Shelter = 0; };

	AUTONOMOUSAICORE_API FAutonMind MakeMind(int32 Seed, float Variation = 0.2f);
	AUTONOMOUSAICORE_API FAutonId AddPerson(FAutonWorld& World, const FString& Name, const FVector& Location, FName Faction, int32 Seed, bool bArmed = false);
	// Tells an agent about every place in the town, as if it had lived there.
	AUTONOMOUSAICORE_API void MakeLocal(FAutonWorld& World, FAutonId Agent);
	AUTONOMOUSAICORE_API FTown AddTown(FAutonWorld& World, const FVector& Center, FName Region, float SupplyScale);
	// A mining town living its day: work, trade, meals, sleep and gossip.
	AUTONOMOUSAICORE_API FTown BuildSettlement(FAutonWorld& World, int32 People, int32 Seed);
	// Many towns, for scale.
	AUTONOMOUSAICORE_API void BuildRegion(FAutonWorld& World, int32 People, int32 Seed);
	// Guards and miners of hostile factions meet at the mine.
	AUTONOMOUSAICORE_API void BuildUprising(FAutonWorld& World, int32 Seed);
}
