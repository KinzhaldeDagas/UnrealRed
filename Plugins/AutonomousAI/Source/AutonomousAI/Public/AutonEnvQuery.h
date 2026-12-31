#pragma once

#include "EnvironmentQuery/EnvQueryContext.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "AutonEnvQuery.generated.h"

// Places where the querier believes enemies are. Never their real positions.
UCLASS(meta=(DisplayName="Autonomous: Believed Threats"))
class AUTONOMOUSAI_API UAutonThreatContext : public UEnvQueryContext
{
	GENERATED_BODY()
	virtual void ProvideContext(FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const override;
};

UENUM()
enum class EAutonPlaceTest : uint8
{
	// Remembered danger, 0 to 1.
	Danger,
	// How often the querier has been there.
	Visits,
	// Share of believed threats that could see the place, 0 to 1.
	ThreatExposure,
	Illumination
};

UCLASS(meta=(DisplayName="Autonomous: Remembered Place"))
class AUTONOMOUSAI_API UAutonPlaceEnvTest : public UEnvQueryTest
{
	GENERATED_BODY()
public:
	UAutonPlaceEnvTest(const FObjectInitializer& ObjectInitializer);
	UPROPERTY(EditDefaultsOnly, Category="Autonomous AI") EAutonPlaceTest Measure = EAutonPlaceTest::Danger;
	virtual void RunTest(FEnvQueryInstance& QueryInstance) const override;
	virtual FText GetDescriptionTitle() const override;
};
