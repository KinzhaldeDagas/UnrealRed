#pragma once

#include "AutonWorld.h"
#include "MassEntityHandle.h"
#include "MassEntityTypes.h"
#include "MassEntityQuery.h"
#include "MassProcessor.h"
#include "AutonMass.generated.h"

// One Mass entity per agent. Other processors, such as crowd rendering, may read it.
USTRUCT()
struct AUTONOMOUSAI_API FAutonHotFragment : public FMassFragment
{
	GENERATED_BODY()
	UPROPERTY() int64 AgentId = 0;
	UPROPERTY() FAutonHot Hot;
};

// Run by UAutonWorldSubsystem at a fixed point in its step, not by a Mass phase.
UCLASS()
class AUTONOMOUSAI_API UAutonIntegrateProcessor : public UMassProcessor
{
	GENERATED_BODY()
public:
	UAutonIntegrateProcessor();
protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
private:
	FMassEntityQuery Query;
};
