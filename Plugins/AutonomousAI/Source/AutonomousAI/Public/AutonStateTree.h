#pragma once

#include "AutonAgentComponent.h"
#include "Conditions/StateTreeAIConditionBase.h"
#include "GameFramework/Actor.h"
#include "Tasks/StateTreeAITask.h"
#include "AutonStateTree.generated.h"

USTRUCT()
struct AUTONOMOUSAI_API FAutonStepTaskData
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category=Context) TObjectPtr<AActor> Actor;
	UPROPERTY(EditAnywhere, Category=Output) FGameplayTag Action;
	UPROPERTY(EditAnywhere, Category=Output) bool bActing = false;
	UPROPERTY() int32 Moves = 0;
	UPROPERTY() FGameplayTag Moving;
};

// Carries out the agent's plan from a StateTree: walks to each step's target and
// publishes the current action, so that states can add animation and effects.
USTRUCT(meta=(DisplayName="Autonomous Plan Step", Category="AI|Autonomous"))
struct AUTONOMOUSAI_API FAutonStepTask : public FStateTreeAITaskBase
{
	GENERATED_BODY()
	using FInstanceDataType = FAutonStepTaskData;
	// Finish when the action ends. Otherwise continue with the following steps.
	UPROPERTY(EditAnywhere, Category=Parameter) bool bFinishAfterStep = false;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct AUTONOMOUSAI_API FAutonActionConditionData
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category=Context) TObjectPtr<AActor> Actor;
};

// True while the agent's action or goal matches the tag, including child tags.
USTRUCT(meta=(DisplayName="Autonomous Action Is", Category="AI|Autonomous"))
struct AUTONOMOUSAI_API FAutonActionCondition : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	using FInstanceDataType = FAutonActionConditionData;
	UPROPERTY(EditAnywhere, Category=Parameter) FGameplayTag Tag;
	UPROPERTY(EditAnywhere, Category=Parameter) bool bMustBeActing = false;
	UPROPERTY(EditAnywhere, Category=Parameter) bool bInvert = false;

	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};
