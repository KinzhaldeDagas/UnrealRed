#include "AutonAssets.h"
#include "GameFramework/Pawn.h"
#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

void UAutonDomainAsset::FillWithDefaultDomain()
{
	Modify();
	Domain = FAutonDomainDef::MakeDefault();
}

void UAutonArchetypeAsset::MakeAgent(const int32 Seed, FAutonAgent& OutAgent, FAutonMind& OutMind) const
{
	FRandomStream Random(Seed);
	auto Vary = [&](float& Trait) { Trait = FMath::Clamp(Trait + Random.FRandRange(-PersonalityVariation, PersonalityVariation), 0.0f, 1.0f); };
	OutAgent.Archetype = GetFName();
	OutAgent.Faction = Faction;
	OutAgent.Occupation = Occupation;
	OutAgent.bArmed = bArmed;
	OutAgent.Hot.WalkSpeed = WalkSpeed;
	OutMind.Seed = Seed;
	OutMind.Personality = Personality;
	Vary(OutMind.Personality.Courage); Vary(OutMind.Personality.Aggression); Vary(OutMind.Personality.Sociability);
	Vary(OutMind.Personality.Diligence); Vary(OutMind.Personality.Greed); Vary(OutMind.Personality.Empathy); Vary(OutMind.Personality.Curiosity);
	OutMind.Schedule = Schedule;
	OutMind.Money = Money;
	OutMind.Inventory = Inventory;
}

#if WITH_EDITOR
EDataValidationResult UAutonDomainAsset::IsDataValid(FDataValidationContext& Context) const
{
	TArray<FString> Errors;
	FAutonDomain::Build(Domain, Errors);
	for (const FString& Error : Errors) { Context.AddError(FText::FromString(Error)); }
	return CombineDataValidationResults(Super::IsDataValid(Context), Errors.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}

EDataValidationResult UAutonArchetypeAsset::IsDataValid(FDataValidationContext& Context) const
{
	bool bValid = true;
	for (const FAutonScheduleEntry& Entry : Schedule)
	{
		if (!Entry.Fact.IsValid() || Entry.StartHour == Entry.EndHour) { Context.AddError(INVTEXT("A schedule entry has no fact or no duration.")); bValid = false; }
	}
	for (const FAutonStack& Stack : Inventory)
	{
		if (!Stack.Item.IsValid() || Stack.Amount < 0.0f) { Context.AddError(INVTEXT("An inventory entry has no item or a negative amount.")); bValid = false; }
	}
	return CombineDataValidationResults(Super::IsDataValid(Context), bValid ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}
#endif
