#pragma once

#include "AutonWorld.h"
#include "UObject/Object.h"
#include "AutonNeuralPolicy.generated.h"

class UNNEModelData;
namespace UE::NNE { class IModelInstanceCPU; }

// EXPERIMENTAL. Nudges goal scores with a network trained elsewhere, for example
// by imitation of recorded decisions. The input is one float per entry of Inputs
// (unknown facts are -1), the output one float in -1..1 per entry of Goals.
UCLASS(BlueprintType)
class AUTONOMOUSAI_API UAutonNeuralPolicy : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TObjectPtr<UNNEModelData> Model;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FString Runtime = TEXT("NNERuntimeORTCpu");
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FGameplayTag> Inputs;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") TArray<FGameplayTag> Goals;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="0", ClampMax="0.5")) float MaxBias = 0.2f;

	// False, with no change to the simulation, when anything does not fit.
	bool Prepare(FString& OutError);
	bool Evaluate(FAutonWorld& World, FAutonId Agent, FString& OutError);
private:
	TSharedPtr<UE::NNE::IModelInstanceCPU> Instance;
};
