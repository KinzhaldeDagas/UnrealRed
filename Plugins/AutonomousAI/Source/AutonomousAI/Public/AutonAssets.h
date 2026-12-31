#pragma once

#include "AutonWorld.h"
#include "Engine/DataAsset.h"
#include "Engine/DeveloperSettings.h"
#include "AutonAssets.generated.h"

// Goals, actions and tasks as an asset. Validated on save and before use.
UCLASS(BlueprintType)
class AUTONOMOUSAI_API UAutonDomainAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AI", meta=(ShowOnlyInnerProperties)) FAutonDomainDef Domain;

	// Replaces the contents with the built-in domain as a starting point.
	UFUNCTION(CallInEditor, Category="AI") void FillWithDefaultDomain();
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};

// A kind of character: temperament, daily routine, belongings and body.
UCLASS(BlueprintType)
class AUTONOMOUSAI_API UAutonArchetypeAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Identity") FName Faction;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Identity") FName Occupation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Identity") bool bArmed = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mind") FAutonPersonality Personality;
	// Each trait is moved by up to this much, repeatably for a given agent.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mind", meta=(ClampMin="0", ClampMax="1")) float PersonalityVariation = 0.15f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mind") TArray<FAutonScheduleEntry> Schedule;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Belongings") float Money = 20.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Belongings") TArray<FAutonStack> Inventory;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Body", meta=(ClampMin="1")) float WalkSpeed = 150.0f;
	// Spawned near a player. Without a class the agent stays abstract.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Body") TSoftClassPtr<APawn> PawnClass;

	void MakeAgent(int32 Seed, FAutonAgent& OutAgent, FAutonMind& OutMind) const;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Autonomous AI"))
class AUTONOMOUSAI_API UAutonSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Config, Category="Simulation") FAutonSimSettings Simulation;
	// Empty uses the built-in domain.
	UPROPERTY(EditAnywhere, Config, Category="Simulation") TSoftObjectPtr<UAutonDomainAsset> Domain;
	// Simulated seconds per real second. 60 makes a day last 24 minutes.
	UPROPERTY(EditAnywhere, Config, Category="Simulation", meta=(ClampMin="0")) float TimeScale = 1.0f;
	UPROPERTY(EditAnywhere, Config, Category="Simulation", meta=(ClampMin="0.02")) float StepIntervalSeconds = 0.1f;
	// Integrate needs and travel with a Mass processor instead of a plain parallel loop.
	UPROPERTY(EditAnywhere, Config, Category="Simulation") bool bUseMass = true;
	// Lowers the number of decisions per step while steps exceed this. The outcome
	// then depends on machine speed, so 0 (off) keeps the simulation repeatable.
	UPROPERTY(EditAnywhere, Config, Category="Performance", meta=(ClampMin="0")) float BudgetMilliseconds = 0.0f;
	UPROPERTY(EditAnywhere, Config, Category="Level of detail") float FullRadius = 6000.0f;
	UPROPERTY(EditAnywhere, Config, Category="Level of detail") float NearRadius = 15000.0f;
	UPROPERTY(EditAnywhere, Config, Category="Level of detail") float RegionalRadius = 60000.0f;
	UPROPERTY(EditAnywhere, Config, Category="Level of detail", meta=(ClampMin="0")) int32 MaxActors = 24;
	// Optional local dialogue model. Only loopback addresses are accepted.
	UPROPERTY(EditAnywhere, Config, Category="Dialogue") bool bEnableDialogueModel = false;
	UPROPERTY(EditAnywhere, Config, Category="Dialogue") FString DialogueUrl = TEXT("http://127.0.0.1:8080/v1/chat/completions");
	UPROPERTY(EditAnywhere, Config, Category="Dialogue") FString DialogueModel;
};
