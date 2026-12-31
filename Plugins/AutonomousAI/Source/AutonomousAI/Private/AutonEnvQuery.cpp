#include "AutonEnvQuery.h"
#include "AIController.h"
#include "AutonTags.h"
#include "AutonWorldSubsystem.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_VectorBase.h"
#include "GameFramework/Pawn.h"

namespace
{
	struct FQuerier
	{
		UAutonWorldSubsystem* Subsystem = nullptr;
		const AActor* Actor = nullptr;
		int32 Index = INDEX_NONE;
		explicit FQuerier(const FEnvQueryInstance& Query)
		{
			const UObject* Owner = Query.Owner.Get();
			const AController* Controller = Cast<AController>(Owner);
			Actor = Controller ? Controller->GetPawn() : Cast<AActor>(Owner);
			Subsystem = Actor ? Actor->GetWorld()->GetSubsystem<UAutonWorldSubsystem>() : nullptr;
			if (Subsystem) { Index = Subsystem->GetSimulation().FindAgent(Subsystem->FindAgentId(Actor)); }
		}
		void GetThreats(TArray<FVector>& Out) const
		{
			if (Index == INDEX_NONE) { return; }
			const FAutonWorld& World = Subsystem->GetSimulation();
			for (const FAutonBelief& Belief : World.Data.Minds[Index].Knowledge.Beliefs)
			{
				if (Belief.Predicate == AutonTags::Belief_Hostile && FAutonKnowledge::Confidence(Belief, World.Data.Now, World.Settings.Memory) > 0.1f) { Out.Add(Belief.Location); }
			}
		}
	};
}

void UAutonThreatContext::ProvideContext(FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const
{
	TArray<FVector> Threats;
	FQuerier(QueryInstance).GetThreats(Threats);
	UEnvQueryItemType_Point::SetContextHelper(ContextData, Threats);
}

UAutonPlaceEnvTest::UAutonPlaceEnvTest(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	Cost = EEnvTestCost::Medium;
	ValidItemType = UEnvQueryItemType_VectorBase::StaticClass();
	SetWorkOnFloatValues(true);
}

FText UAutonPlaceEnvTest::GetDescriptionTitle() const
{
	return FText::Format(INVTEXT("Autonomous: {0}"), StaticEnum<EAutonPlaceTest>()->GetDisplayNameTextByValue(static_cast<int64>(Measure)));
}

void UAutonPlaceEnvTest::RunTest(FEnvQueryInstance& QueryInstance) const
{
	const FQuerier Querier(QueryInstance);
	if (Querier.Index == INDEX_NONE) { return; }
	UObject* Owner = QueryInstance.Owner.Get();
	FloatValueMin.BindData(Owner, QueryInstance.QueryID);
	FloatValueMax.BindData(Owner, QueryInstance.QueryID);
	const float Low = FloatValueMin.GetValue();
	const float High = FloatValueMax.GetValue();
	const FAutonWorld& World = Querier.Subsystem->GetSimulation();
	const FAutonMemory& Memory = World.Data.Minds[Querier.Index].Memory;
	const UWorld& EngineWorld = *Querier.Actor->GetWorld();
	TArray<FVector> Threats;
	if (Measure == EAutonPlaceTest::ThreatExposure) { Querier.GetThreats(Threats); }
	for (FEnvQueryInstance::ItemIterator It(this, QueryInstance); It; ++It)
	{
		const FVector Place = GetItemLocation(QueryInstance, It.GetIndex());
		float Value = 0.0f;
		switch (Measure)
		{
		case EAutonPlaceTest::Danger: Value = Memory.DangerAt(Place, World.Data.Now); break;
		case EAutonPlaceTest::Visits: Value = static_cast<float>(Memory.VisitsAt(Place)); break;
		case EAutonPlaceTest::Illumination: Value = AutonSenses::EstimateIllumination(EngineWorld, Place + FVector(0, 0, 60), Querier.Actor); break;
		case EAutonPlaceTest::ThreatExposure:
			for (const FVector& Threat : Threats)
			{
				Value += Querier.Subsystem->GetSightCache().IsVisible(EngineWorld, Threat + FVector(0, 0, 60), Place + FVector(0, 0, 60), Querier.Actor, nullptr) ? 1.0f / Threats.Num() : 0.0f;
			}
			break;
		}
		It.SetScore(TestPurpose, FilterType, Value, Low, High);
	}
}
