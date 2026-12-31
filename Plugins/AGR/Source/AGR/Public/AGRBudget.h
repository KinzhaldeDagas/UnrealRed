#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "AGRBudget.generated.h"

class UAGRReconstruction;
class UStaticMeshComponent;

struct FAGRCandidate
{
	float Pixels = 0;  // deepest relief on screen
	int64 Bytes = 0;   // height textures
	uint32 Group = 0;  // components of one reconstruction share their textures
	bool bWasDisplaced = false;
};

/** Keeps the components that show the most relief displaced and draws the others flat. */
UCLASS()
class AGR_API UAGRBudgetSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override { return WorldType == EWorldType::Game || WorldType == EWorldType::PIE; }
	virtual void Tick(float DeltaTime) override;
	virtual void Deinitialize() override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UAGRBudgetSubsystem, STATGROUP_Tickables); }
	// Pure rule, public for tests. Components already displaced keep their place a little longer.
	static TArray<bool> Choose(const TArray<FAGRCandidate>& Candidates, int32 MaxComponents, int64 MaxBytes, float MinPixels);
	int32 NumDisplaced = 0, NumFlat = 0;
private:
	void Review();
	void Pace();
	float Wait = 0, SmoothedGpuMs = 0, OriginalDicing = 0;
	TMap<TWeakObjectPtr<UStaticMeshComponent>, bool> State;
};
