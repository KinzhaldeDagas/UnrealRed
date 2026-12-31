#include "AutonActors.h"
#include "AutonAgentComponent.h"
#include "AutonAssets.h"
#include "AutonScenarios.h"
#include "AutonTags.h"
#include "AutonWorldSubsystem.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#if WITH_GAMEPLAY_DEBUGGER
#include "GameplayDebugger.h"
#include "GameplayDebuggerCategory.h"
#endif

namespace
{
	FAutoConsoleCommandWithWorldAndArgs DemoCommand(TEXT("Auton.Demo"), TEXT("Adds a scenario to the simulation: settlement | region <people> | uprising"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			UAutonWorldSubsystem* Subsystem = World ? World->GetSubsystem<UAutonWorldSubsystem>() : nullptr;
			if (!Subsystem) { return; }
			const FString Name = Args.IsEmpty() ? TEXT("settlement") : Args[0];
			if (Name == TEXT("uprising")) { AutonScenarios::BuildUprising(Subsystem->GetSimulation(), 1); }
			else if (Name == TEXT("region")) { AutonScenarios::BuildRegion(Subsystem->GetSimulation(), FMath::Clamp(Args.IsValidIndex(1) ? FCString::Atoi(*Args[1]) : 1000, 1, 50000), 1); }
			else { AutonScenarios::BuildSettlement(Subsystem->GetSimulation(), 20, 1); }
		}));

	FAutoConsoleCommandWithWorldAndArgs DescribeCommand(TEXT("Auton.Describe"), TEXT("Logs what an agent wants, knows and plans: Auton.Describe <id>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UAutonWorldSubsystem* Subsystem = World ? World->GetSubsystem<UAutonWorldSubsystem>() : nullptr;
			if (Subsystem && !Args.IsEmpty()) { UE_LOG(LogTemp, Display, TEXT("%s"), *Subsystem->DescribeAgent(FCString::Atoi64(*Args[0]))); }
		}));

#if WITH_GAMEPLAY_DEBUGGER
	class FAutonDebuggerCategory : public FGameplayDebuggerCategory
	{
	public:
		static TSharedRef<FGameplayDebuggerCategory> MakeInstance() { return MakeShareable(new FAutonDebuggerCategory()); }

		virtual void CollectData(APlayerController* Player, AActor* DebugActor) override
		{
			const UAutonWorldSubsystem* Subsystem = Player ? Player->GetWorld()->GetSubsystem<UAutonWorldSubsystem>() : nullptr;
			if (!Subsystem) { return; }
			const FAutonWorld& World = Subsystem->GetSimulation();
			int32 Lods[4] = {};
			for (const FAutonAgent& Agent : World.Data.Agents) { ++Lods[static_cast<int32>(Agent.Lod)]; }
			AddTextLine(FString::Printf(TEXT("{yellow}Agents %d  actors %d  mass %d  full/near/regional/dormant %d/%d/%d/%d  hour %.1f"), World.Data.Agents.Num(),
				Subsystem->GetActorCount(), Subsystem->GetMassEntityCount(), Lods[0], Lods[1], Lods[2], Lods[3], World.GetHour()));
			AddTextLine(FString::Printf(TEXT("Thinks %d  deferred %d  planner nodes %d"), World.LastStep.Thinks, World.LastStep.Deferred, World.LastStep.PlannerNodes));
			const int32 Index = World.FindAgent(Subsystem->FindAgentId(DebugActor));
			if (Index == INDEX_NONE) { AddTextLine(TEXT("{red}Select an actor with an Auton Agent component.")); return; }
			TArray<FString> Lines;
			World.Describe(World.Data.Agents[Index].Id).ParseIntoArrayLines(Lines);
			for (const FString& Line : Lines) { AddTextLine(Line); }
			for (const FAutonBelief& Belief : World.Data.Minds[Index].Knowledge.Beliefs)
			{
				// Green seen, yellow heard from others, blue inferred.
				const FColor Color = Belief.Source == EAutonSource::Observed ? FColor::Green : Belief.Source == EAutonSource::Communicated ? FColor::Yellow : FColor::Cyan;
				AddShape(FGameplayDebuggerShape::MakePoint(Belief.Location + FVector(0, 0, 50), 20.0f, Color, Belief.Predicate.GetTagLeafName().ToString()));
			}
			AddShape(FGameplayDebuggerShape::MakeSegment(World.Data.Agents[Index].Hot.Location, World.Data.Agents[Index].Hot.Destination, FColor::White));
		}
		virtual void DrawData(APlayerController*, FGameplayDebuggerCanvasContext&) override {}
	};
#endif
}

class FAutonomousAIModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
#if WITH_GAMEPLAY_DEBUGGER
		IGameplayDebugger::Get().RegisterCategory("Autonomous", IGameplayDebugger::FOnGetCategory::CreateStatic(&FAutonDebuggerCategory::MakeInstance), EGameplayDebuggerCategoryState::EnabledInGameAndSimulate);
		IGameplayDebugger::Get().NotifyCategoriesChanged();
#endif
	}
	virtual void ShutdownModule() override
	{
#if WITH_GAMEPLAY_DEBUGGER
		if (IGameplayDebugger::IsAvailable()) { IGameplayDebugger::Get().UnregisterCategory("Autonomous"); IGameplayDebugger::Get().NotifyCategoriesChanged(); }
#endif
	}
};

IMPLEMENT_MODULE(FAutonomousAIModule, AutonomousAI)
