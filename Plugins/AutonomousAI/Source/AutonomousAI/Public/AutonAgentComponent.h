#pragma once

#include "AITypes.h"
#include "AutonWorld.h"
#include "Components/ActorComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionTypes.h"
#include "SmartObjectRuntime.h"
#include "UObject/Interface.h"
#include "AutonAgentComponent.generated.h"

class AAIController;
class UAutonArchetypeAsset;
class UAutonWorldSubsystem;

UINTERFACE(BlueprintType)
class AUTONOMOUSAI_API UAutonBodyProvider : public UInterface { GENERATED_BODY() };

// Implemented by a character with its own damage model (dismemberment, Chaos
// Flesh, ragdolls). Call UAutonAgentComponent::RefreshBody after it changes.
class AUTONOMOUSAI_API IAutonBodyProvider
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintNativeEvent, Category="Autonomous AI") FAutonBody GetAutonBody() const;
};

UENUM(BlueprintType)
enum class EAutonGait : uint8 { Normal, Limping, Crawling, Incapacitated };

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FAutonActionEvent, FGameplayTag, Action, AActor*, Target, FVector, Location);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAutonBodyEvent, const FAutonBody&, Body, EAutonGait, Gait);

// Connects an Actor to one simulated agent: senses in, movement and actions out.
UCLASS(ClassGroup=AI, meta=(BlueprintSpawnableComponent))
class AUTONOMOUSAI_API UAutonAgentComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UAutonAgentComponent();

	// Used when the Actor was placed in the level instead of spawned for an agent.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Autonomous AI") TObjectPtr<UAutonArchetypeAsset> Archetype;
	// A player or scripted character: perceived by others, makes no decisions.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Autonomous AI") bool bHasMind = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Autonomous AI") bool bScaleMovementWithInjury = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Autonomous AI", meta=(ClampMin="1")) float MaxHealth = 100.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Autonomous AI") float AcceptanceRadius = 80.0f;
	// Set when a StateTree carries out the steps.
	UPROPERTY(BlueprintReadWrite, Category="Autonomous AI") bool bExternallyDriven = false;

	// The Actor should now perform this action, for example play its animation.
	UPROPERTY(BlueprintAssignable, Category="Autonomous AI") FAutonActionEvent OnActionStarted;
	UPROPERTY(BlueprintAssignable, Category="Autonomous AI") FAutonBodyEvent OnBodyChanged;

	UFUNCTION(BlueprintPure, Category="Autonomous AI") int64 GetAgentId() const { return AgentId; }
	UFUNCTION(BlueprintPure, Category="Autonomous AI") EAutonGait GetGait() const;
	UFUNCTION(BlueprintPure, Category="Autonomous AI") FGameplayTag GetGoal() const;
	UFUNCTION(BlueprintPure, Category="Autonomous AI") FGameplayTag GetAction() const;
	UFUNCTION(BlueprintPure, Category="Autonomous AI") EAutonPhase GetPhase() const;
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void RefreshBody(AActor* Cause = nullptr);
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void ReportActionFailed(bool bTargetUnreachable = false);

	void BindAgent(int64 InAgentId);
	// Called by the subsystem after each simulation step.
	void UpdateFromSimulation();
	bool BeginMove();
	void StopMove();
	// A step wants to travel and nobody has requested its movement yet.
	bool NeedsMove() const;
	// A StateTree let go; the component drives the current step again.
	void ResumeOwnControl() { bExternallyDriven = false; SeenRevision = INDEX_NONE; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	const FAutonMind* GetMind() const;
	const FAutonAgent* GetAgent() const;
	AAIController* GetController() const;
	void BindController();
	void Look();
	// False when the place has slots but none is free.
	bool ClaimSmartObject(const FVector& Near);
	void ReleaseSmartObject();
	UFUNCTION() void HandleStimulus(AActor* Actor, FAIStimulus Stimulus);
	UFUNCTION() void HandleMoveCompleted(FAIRequestID RequestId, EPathFollowingResult::Type Result);
	UFUNCTION() void HandleDamage(AActor* DamagedActor, float Damage, const UDamageType* DamageType, AController* InstigatedBy, AActor* Causer);

	UPROPERTY(Transient) TObjectPtr<UAutonWorldSubsystem> Subsystem;
	TWeakObjectPtr<AAIController> BoundController;
	int64 AgentId = 0;
	int32 SeenRevision = INDEX_NONE;
	int32 MoveRevision = INDEX_NONE;
	EAutonPhase SeenPhase = EAutonPhase::Idle;
	FAIRequestID MoveId;
	FSmartObjectClaimHandle Claim;
	double NextLook = 0.0;
	float UninjuredSpeed = 0.0f;
	bool bRequestingMove = false;
};
