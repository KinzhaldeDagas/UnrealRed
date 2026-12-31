#pragma once

#include "AIController.h"
#include "AutonWorld.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "Physics/Experimental/ChaosEventType.h"
#include "AutonActors.generated.h"

class UAISenseConfig_Hearing;
class UAISenseConfig_Sight;

// Controller with sight and hearing set up for the framework.
UCLASS()
class AUTONOMOUSAI_API AAutonAIController : public AAIController
{
	GENERATED_BODY()
public:
	AAutonAIController();
};

// A place that offers something: a market, a well, a bunk.
UCLASS()
class AUTONOMOUSAI_API AAutonSiteActor : public AActor
{
	GENERATED_BODY()
public:
	AAutonSiteActor();
	// Location is taken from the Actor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Autonomous AI") FAutonSite Site;
	UFUNCTION(BlueprintPure, Category="Autonomous AI") int64 GetSiteId() const { return SiteId; }
protected:
	virtual void BeginPlay() override;
private:
	int64 SiteId = 0;
};

// Reports Chaos destruction of its Actor as something agents may hear and
// investigate. On a site Actor the place also becomes unusable.
UCLASS(ClassGroup=AI, meta=(BlueprintSpawnableComponent))
class AUTONOMOUSAI_API UAutonDestructibleComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Autonomous AI") float NoiseRadius = 4000.0f;
	UFUNCTION(BlueprintCallable, Category="Autonomous AI") void ReportDestroyed(FVector Location);
protected:
	virtual void BeginPlay() override;
private:
	UFUNCTION() void HandleBreak(const FChaosBreakEvent& Event);
	double NextReport = 0.0;
};

// Plain capsule character for trying the framework without any content.
UCLASS()
class AUTONOMOUSAI_API AAutonDemoCharacter : public ACharacter
{
	GENERATED_BODY()
public:
	AAutonDemoCharacter();
};
