#pragma once

#include "AutonSenses.h"
#include "AutonWorld.h"
#include "MassEntityHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "AutonWorldSubsystem.generated.h"

class UAutonAgentComponent;
class UAutonArchetypeAsset;
class UAutonIntegrateProcessor;

// Runs the simulation in a game world and gives nearby agents a body.
UCLASS()
class AUTONOMOUSAI_API UAutonWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UAutonWorldSubsystem, STATGROUP_Tickables); }
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override { return Type == EWorldType::Game || Type == EWorldType::PIE; }

	FAutonWorld& GetSimulation() { return Simulation; }
	const FAutonWorld& GetSimulation() const { return Simulation; }
	FAutonSightCache& GetSightCache() { return SightCache; }

	UFUNCTION(BlueprintCallable, Category="Autonomous AI") int64 AddAgent(UAutonArchetypeAsset* Archetype, FVector Location, const FString& Name, int32 Seed = 0);
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") int64 AddSite(const FAutonSite& Site) { return Simulation.AddSite(Site); }
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void SetSiteUsable(int64 Site, bool bUsable) { Simulation.SetSiteUsable(Site, bUsable); }
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void AddRegion(const FAutonRegion& Region) { Simulation.Data.Regions.Add(Region); }
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void SetWeather(FName Region, float Severity) { Simulation.SetWeather(Region, Severity); }
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void SetFactionStanding(FName A, FName B, float Standing) { Simulation.SetStanding(A, B, Standing); }
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void ScheduleEvent(const FAutonWorldEvent& Event) { Simulation.ScheduleEvent(Event); }
	// An explosion, collapse or loud noise. Also drops cached lines of sight.
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void ReportDisturbance(FVector Location, float Radius, float Intensity);
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") bool ProposeGoal(int64 Agent, FGameplayTag Goal, float Bias, float Seconds) { return Simulation.ProposeGoal(Agent, Goal, Bias, Seconds); }
	// Sends each member to at most one location. Returns how many accepted.
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") int32 AssignGroup(const TArray<int64>& Members, const TArray<FVector>& Locations);
	UFUNCTION(BlueprintPure, Category="Autonomous AI") FString DescribeAgent(int64 Agent) const { return Simulation.Describe(Agent); }
	UFUNCTION(BlueprintPure, Category="Autonomous AI") AActor* FindActor(int64 Agent) const;
	UFUNCTION(BlueprintPure, Category="Autonomous AI") int64 FindAgentId(const AActor* Actor) const;
	// Call before loading a save in a new session, or its agents of this archetype cannot get bodies.
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void RegisterArchetype(UAutonArchetypeAsset* Archetype);
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") bool SaveSimulation(TArray<uint8>& OutBytes) const { return Simulation.Save(OutBytes); }
	// Actors spawned for agents are removed; actors placed in the level keep their agent if it is in the save.
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") bool LoadSimulation(const TArray<uint8>& Bytes, FString& OutError);

	void RegisterActor(int64 Agent, UAutonAgentComponent* Component);
	void UnregisterActor(int64 Agent, UAutonAgentComponent* Component);
	int64 ResolveAttacker(const AActor* Attacker) const;
	int32 GetActorCount() const { return Bodies.Num(); }
	int32 GetMassEntityCount() const { return Entities.Num(); }

private:
	struct FBody { TWeakObjectPtr<UAutonAgentComponent> Component; bool bSpawned = false; };
	void UpdateDetail();
	void SpawnBody(int32 Index);
	void RetireBody(int64 Agent);
	bool IsGroundReady(const FVector& Location) const;
	bool IntegrateWithMass(float Seconds);
	void ReleaseEntities();

	FAutonWorld Simulation;
	FAutonSightCache SightCache;
	TMap<int64, FBody> Bodies;
	TMap<TObjectKey<AActor>, int64> ActorIds;
	UPROPERTY(Transient) TMap<FName, TObjectPtr<UAutonArchetypeAsset>> Archetypes;
	UPROPERTY(Transient) TObjectPtr<UAutonIntegrateProcessor> Processor;
	TArray<FMassEntityHandle> Entities;
	float Accumulated = 0.0f;
	double NextDetailUpdate = 0.0;
	int32 ConfiguredThinks = 64;
	int64 PendingAttacker = 0;
};
