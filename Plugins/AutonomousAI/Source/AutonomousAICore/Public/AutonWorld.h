#pragma once

#include "Async/Future.h"
#include "AutonMind.h"
#include "AutonPlanning.h"
#include "AutonWorld.generated.h"

UENUM(BlueprintType)
enum class EAutonLod : uint8 { Full, Near, Regional, Dormant };

UENUM(BlueprintType)
enum class EAutonPhase : uint8 { Idle, Traveling, Acting };

// The part of an agent that changes every step. Mass owns a copy while it integrates.
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonHot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FVector Destination = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float WalkSpeed = 150.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") bool bTraveling = false;
	// A spawned Actor owns this agent's movement.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") bool bEmbodied = false;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonNeeds Needs;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonBody Body;

	void Integrate(double Seconds);
	float CurrentSpeed() const { return WalkSpeed * (0.15f + 0.85f * Body.Mobility); }
};

// What others can see of an agent. Read by all worker threads while thinking.
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonAgent
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Id = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FString Name;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FName Archetype;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FName Occupation;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FName Faction;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonHot Hot;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") bool bArmed = false;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") bool bSurrendered = false;
	// False for a player: others perceive and remember it, but it never plans.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") bool bHasMind = true;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") EAutonLod Lod = EAutonLod::Regional;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonHeldFact
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FGameplayTag Fact;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Value = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double Until = 0.0;
};

// Private to its agent: only that agent's own thinking may write it.
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonMind
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonPersonality Personality;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonEmotion Emotion;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonKnowledge Knowledge;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FAutonMemory Memory;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonRelationship> Relationships;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonStack> Inventory;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Money = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonScheduleEntry> Schedule;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonOutcome> Outcomes;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonHeldFact> Facts;
	// Validated suggestions from dialogue models or policies: Fact is a goal.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonHeldFact> GoalBias;

	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FGameplayTag Goal;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float GoalScore = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FGameplayTag> Plan;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int32 Step = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") EAutonPhase Phase = EAutonPhase::Idle;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Target = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double StepDeadline = 0.0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double NextThink = 0.0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double LastThink = 0.0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int32 Seed = 0;
	// Changes whenever the agent starts, finishes or abandons a step.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int32 Revision = 0;

	// Debug view of the latest decision.
	UPROPERTY(BlueprintReadOnly, Transient, Category="AI") TArray<FAutonHeldFact> LastScores;
	bool bRestartPlan = false;

	float GetItem(FGameplayTag Item) const;
	void AddItem(FGameplayTag Item, float Amount);
	const FAutonRelationship* FindRelationship(FAutonId Other) const;
	FAutonRelationship& GetRelationship(FAutonId Other);
	FAutonOutcome& GetOutcome(FGameplayTag Action);
	void HoldFact(FGameplayTag Fact, float Value, double Until);
	FGameplayTag CurrentAction() const { return Plan.IsValidIndex(Step) ? Plan[Step] : FGameplayTag(); }
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonSite
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Id = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FName Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FName Region;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FGameplayTagContainer Offers;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FVector Location = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Radius = 400.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") TArray<FAutonStack> Stock;
	// Same items as Stock: how much returns per hour, up to Capacity.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") TArray<FAutonStack> RegrowthPerHour;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Capacity = 50.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Money = 500.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") bool bUsable = true;

	float GetStock(FGameplayTag Item) const;
	void AddStock(FGameplayTag Item, float Amount);
	// Scarce goods cost more: 1x when full, 3x when empty.
	float PriceFactor(FGameplayTag Item) const { return 3.0f - 2.0f * FMath::Clamp(GetStock(Item) / FMath::Max(Capacity, 1.0f), 0.0f, 1.0f); }
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonRegion
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FName Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FBox Bounds = FBox(ForceInit);
	// 0 calm, 1 life-threatening.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Weather = 0.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonFactionRelation
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FName A;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FName B;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="-1", ClampMax="1")) float Standing = 0.0f;
};

UENUM(BlueprintType)
enum class EAutonWorldEvent : uint8 { Weather, SiteDestroyed, SiteRestored, Disturbance };

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonWorldEvent
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") EAutonWorldEvent Type = EAutonWorldEvent::Disturbance;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") double Time = 0.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FName Region;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") int64 Site = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FVector Location = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Radius = 3000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Value = 1.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonSimSettings
{
	GENERATED_BODY()
	// Per simulation step. Agents over budget think on a later step, most overdue first.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="1")) int32 MaxThinksPerStep = 64;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="16")) int32 MaxPlannerNodes = 1500;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") bool bParallel = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="0.1")) float MaxStepSeconds = 60.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ThinkSecondsFull = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ThinkSecondsNear = 5.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ThinkSecondsRegional = 60.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ThinkSecondsDormant = 600.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float SightRadius = 2500.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ReachRadius = 300.0f;
	// A new goal must beat the current one by this factor to interrupt a step.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="1")) float InterruptFactor = 1.25f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float TravelCostPerMeter = 0.01f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") FAutonMemorySettings Memory;
};

// Everything that is saved.
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonWorldData
{
	GENERATED_BODY()
	UPROPERTY(SaveGame) double Now = 8.0 * 3600.0;
	UPROPERTY(SaveGame) int64 NextId = 1;
	UPROPERTY(SaveGame) TArray<FAutonAgent> Agents;
	// Parallel to Agents.
	UPROPERTY(SaveGame) TArray<FAutonMind> Minds;
	UPROPERTY(SaveGame) TArray<FAutonSite> Sites;
	UPROPERTY(SaveGame) TArray<FAutonRegion> Regions;
	UPROPERTY(SaveGame) TArray<FAutonFactionRelation> Factions;
	UPROPERTY(SaveGame) TArray<FAutonWorldEvent> Events;
};

struct FAutonStepStats
{
	int32 Thinks = 0;
	int32 Deferred = 0;
	int32 Replans = 0;
	int32 ReusedPlans = 0;
	int32 PlannerNodes = 0;
	int32 StepsCompleted = 0;
	int32 StepsFailed = 0;
};

struct FAutonObjective
{
	FVector Location = FVector::ZeroVector;
	int32 Slots = 1;
};

// Headless and engine-world independent. All calls must come from one thread at
// a time; worker threads are used only inside Step.
class AUTONOMOUSAICORE_API FAutonWorld
{
public:
	static constexpr FAutonId FirstSiteId = 1ll << 40;
	static constexpr FAutonId FirstEventId = 1ll << 41;
	// Returns whether the action really worked. The world, not the plan, decides.
	using FActionHandler = TFunction<bool(FAutonWorld&, int32 Agent, const FAutonActionDef&)>;

	FAutonWorld();

	void SetDomain(TSharedRef<const FAutonDomain> InDomain);
	const FAutonDomain& GetDomain() const { return *Domain; }
	void RegisterAction(FGameplayTag Action, FActionHandler Handler) { Handlers.Add(Action, MoveTemp(Handler)); }

	FAutonId AddAgent(FAutonAgent Agent, FAutonMind Mind);
	void RemoveAgent(FAutonId Id);
	FAutonId AddSite(FAutonSite Site);
	int32 FindAgent(FAutonId Id) const { const int32* Index = AgentIndex.Find(Id); return Index ? *Index : INDEX_NONE; }
	FAutonSite* FindSite(FAutonId Id) { return Data.Sites.FindByPredicate([Id](const FAutonSite& Site) { return Site.Id == Id; }); }

	// Advances simulated time in steps of at most MaxStepSeconds.
	void Advance(double Seconds);
	// bIntegrated: somebody else (Mass) already advanced every FAutonHot.
	void Step(double Seconds, bool bIntegrated = false);

	// Information entering a mind. These are the only ways an agent learns.
	bool Tell(FAutonId Id, const FAutonBelief& Belief);
	void SeeAgent(FAutonId Observer, FAutonId Seen, float Confidence);
	void Converse(FAutonId A, FAutonId B);

	// Things that happen to agents or places.
	void Harm(FAutonId Victim, FAutonId Attacker, float Amount);
	void SetBody(FAutonId Id, const FAutonBody& Body, FAutonId Cause = 0);
	void Disturb(const FVector& Location, float Radius, float Intensity);
	void ScheduleEvent(const FAutonWorldEvent& Event);
	void SetWeather(FName Region, float Severity);
	void SetSiteUsable(FAutonId Site, bool bUsable);
	void SetStanding(FName A, FName B, float Standing);
	float GetStanding(FName A, FName B) const;
	// Suggests a goal. Rejected unless the domain allows outside influence on it.
	bool ProposeGoal(FAutonId Id, FGameplayTag Goal, float Bias, float Seconds);
	void Wake(FAutonId Id, bool bInvalidatePlan = false);

	// Embodied agents: the Actor carries out steps and reports back. Reports for
	// an older revision are ignored.
	bool NotifyArrived(FAutonId Id, int32 Revision);
	bool NotifyFailed(FAutonId Id, int32 Revision, bool bTargetUnreachable);
	void SetEmbodied(FAutonId Id, bool bEmbodied);
	void SetLocation(FAutonId Id, const FVector& Location);
	void SetLod(FAutonId Id, EAutonLod Lod);

	// Cheapest assignment first; each member gets at most one objective.
	// Result has one objective index (or INDEX_NONE) per member.
	TArray<int32> AssignObjectives(TConstArrayView<FAutonId> Members, TConstArrayView<FAutonObjective> Objectives) const;

	float GetHour() const { return static_cast<float>(FMath::Fmod(Data.Now, 86400.0) / 3600.0); }
	int32 CountPopulation(FName Region, bool bAliveOnly = true) const;
	FName FindRegion(const FVector& Location) const;
	bool IsHostile(int32 Observer, int32 Other) const;
	FString Describe(FAutonId Id) const;
	// Facts as the agent believes them now. For debugging, tests and policies.
	FAutonState ProjectState(int32 Agent) const;

	// Versioned and checksummed. Load leaves the world untouched when it fails.
	bool Save(TArray<uint8>& OutBytes) const;
	// Copies the state now and packs it on a worker thread. Empty on failure.
	TFuture<TArray<uint8>> SaveAsync() const;
	bool Load(TConstArrayView<uint8> Bytes, FString& OutError);
	uint32 Checksum() const;

	// An embodied character must be hurt by the game, not by the simulation.
	TFunction<void(FAutonId Attacker, FAutonId Victim, float Amount)> OnEmbodiedAttack;

	FAutonWorldData Data;
	FAutonSimSettings Settings;
	FAutonStepStats LastStep;

private:
	struct FThought { bool bReplan = false; bool bReused = false; int32 Nodes = 0; };

	void RegisterDefaultActions();
	void RebuildIndex();
	void RebuildGrid();
	void ForNeighbours(const FVector& Location, float Radius, TFunctionRef<bool(int32)> Visit) const;
	void Observe(int32 Agent);
	void Think(int32 Agent, FThought& Out);
	void StartStep(int32 Agent);
	void FinishStep(int32 Agent, bool bSuccess);
	void AbandonPlan(int32 Agent);
	bool Perform(int32 Agent);
	void ApplyOwnEffects(int32 Agent, const FAutonActionDef& Action, bool bGoodsToo);
	const FAutonBelief* ChooseTarget(int32 Agent, FGameplayTag Predicate) const;
	FAutonActionCosts MakeCosts(int32 Agent) const;
	void SeeAgentAt(int32 Observer, int32 Seen, float Confidence);
	bool LearnBelief(int32 Agent, const FAutonBelief& Belief);
	void Experience(int32 Agent, FGameplayTag Event, FAutonId Subject, float Importance, float Valence);
	void TellNews(int32 Speaker, int32 Listener);
	FAutonSite* SiteForAction(int32 Agent);
	bool IsClaimedByAlly(int32 Agent, FGameplayTag Action, FAutonId Target) const;
	float ThinkInterval(EAutonLod Lod) const;
	void Die(int32 Agent, FAutonId Cause);
	void RunEvent(const FAutonWorldEvent& Event);

	TSharedPtr<const FAutonDomain> Domain;
	TArray<FGameplayTag> TargetPredicates;
	TArray<int32> InventorySymbols;
	TMap<FGameplayTag, FActionHandler> Handlers;
	TMap<FAutonId, int32> AgentIndex;
	TMap<FIntPoint, TArray<int32>> Grid;
};
