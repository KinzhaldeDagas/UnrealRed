#include "AutonNeuralPolicy.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCPU.h"

bool UAutonNeuralPolicy::Prepare(FString& OutError)
{
	Instance.Reset();
	if (!Model || Inputs.IsEmpty() || Goals.IsEmpty()) { OutError = TEXT("The policy needs a model, inputs and goals."); return false; }
	const TWeakInterfacePtr<INNERuntimeCPU> Cpu = UE::NNE::GetRuntime<INNERuntimeCPU>(Runtime);
	if (!Cpu.IsValid()) { OutError = FString::Printf(TEXT("Neural runtime %s is not available. Is its plugin enabled?"), *Runtime); return false; }
	if (Cpu->CanCreateModelCPU(Model) != UE::NNE::EResultStatus::Ok) { OutError = TEXT("The runtime cannot run this model."); return false; }
	const TSharedPtr<UE::NNE::IModelCPU> Loaded = Cpu->CreateModelCPU(Model);
	TSharedPtr<UE::NNE::IModelInstanceCPU> Created = Loaded ? Loaded->CreateModelInstanceCPU() : nullptr;
	if (!Created || Created->GetInputTensorDescs().Num() != 1 || Created->GetOutputTensorDescs().Num() != 1
		|| Created->GetInputTensorDescs()[0].GetDataType() != ENNETensorDataType::Float || Created->GetOutputTensorDescs()[0].GetDataType() != ENNETensorDataType::Float)
	{
		OutError = TEXT("The model must have one float input and one float output.");
		return false;
	}
	const uint32 Shape[] = { 1u, static_cast<uint32>(Inputs.Num()) };
	const UE::NNE::FTensorShape InputShape = UE::NNE::FTensorShape::Make(Shape);
	if (Created->SetInputTensorShapes(MakeArrayView(&InputShape, 1)) != UE::NNE::EResultStatus::Ok) { OutError = TEXT("The model does not accept this number of inputs."); return false; }
	if (Created->GetOutputTensorShapes().Num() != 1 || Created->GetOutputTensorShapes()[0].Volume() != static_cast<uint64>(Goals.Num())) { OutError = TEXT("The model does not produce one value per goal."); return false; }
	Instance = MoveTemp(Created);
	return true;
}

bool UAutonNeuralPolicy::Evaluate(FAutonWorld& World, const FAutonId Agent, FString& OutError)
{
	const int32 Index = World.FindAgent(Agent);
	if (!Instance || Index == INDEX_NONE) { OutError = TEXT("The policy is not prepared or the agent does not exist."); return false; }
	const FAutonState State = World.ProjectState(Index);
	TArray<float> In, Out;
	for (const FGameplayTag Input : Inputs) { const float Value = World.GetDomain().GetFact(State, Input); In.Add(AutonIsKnown(Value) ? Value : -1.0f); }
	Out.SetNumZeroed(Goals.Num());
	const UE::NNE::FTensorBindingCPU InBinding{ In.GetData(), In.Num() * sizeof(float) };
	const UE::NNE::FTensorBindingCPU OutBinding{ Out.GetData(), Out.Num() * sizeof(float) };
	if (Instance->RunSync(MakeArrayView(&InBinding, 1), MakeArrayView(&OutBinding, 1)) != UE::NNE::EResultStatus::Ok) { OutError = TEXT("The model failed to run."); return false; }
	for (const float Value : Out) { if (!FMath::IsFinite(Value)) { OutError = TEXT("The model produced an invalid number."); return false; } }
	// ProposeGoal still refuses goals the domain protects, such as survival.
	for (int32 Goal = 0; Goal < Goals.Num(); ++Goal) { World.ProposeGoal(Agent, Goals[Goal], FMath::Clamp(Out[Goal], -1.0f, 1.0f) * MaxBias, 30.0f); }
	return true;
}
