#include "AutonStateTree.h"
#include "StateTreeExecutionContext.h"

namespace
{
	UAutonAgentComponent* FindComponent(const AActor* Actor) { return Actor ? Actor->FindComponentByClass<UAutonAgentComponent>() : nullptr; }
}

EStateTreeRunStatus FAutonStepTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	UAutonAgentComponent* Component = FindComponent(Data.Actor);
	if (!Component) { return EStateTreeRunStatus::Failed; }
	Component->bExternallyDriven = true;
	Data.Moves = 0;
	Data.Moving = FGameplayTag();
	Data.bActing = false;
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FAutonStepTask::Tick(FStateTreeExecutionContext& Context, float) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	UAutonAgentComponent* Component = FindComponent(Data.Actor);
	if (!Component) { return EStateTreeRunStatus::Failed; }
	const bool bWasActing = Data.bActing;
	const EAutonPhase Phase = Component->GetPhase();
	Data.Action = Component->GetAction();
	Data.bActing = Phase == EAutonPhase::Acting;
	if (Phase == EAutonPhase::Traveling)
	{
		if (Component->NeedsMove()) { ++Data.Moves; Data.Moving = Data.Action; Component->BeginMove(); }
	}
	if (bFinishAfterStep && bWasActing && !Data.bActing) { return EStateTreeRunStatus::Succeeded; }
	return EStateTreeRunStatus::Running;
}

void FAutonStepTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult&) const
{
	if (UAutonAgentComponent* Component = FindComponent(Context.GetInstanceData(*this).Actor))
	{
		Component->StopMove();
		Component->ResumeOwnControl();
	}
}

bool FAutonActionCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	const UAutonAgentComponent* Component = FindComponent(Context.GetInstanceData(*this).Actor);
	const bool bMatches = Component && (Component->GetAction().MatchesTag(Tag) || Component->GetGoal().MatchesTag(Tag))
		&& (!bMustBeActing || Component->GetPhase() == EAutonPhase::Acting);
	return bMatches != bInvert;
}
