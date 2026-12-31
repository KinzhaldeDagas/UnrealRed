#pragma once

#include "AutonMind.h"
#include "AutonSenses.generated.h"

USTRUCT(BlueprintType)
struct AUTONOMOUSAI_API FAutonSightInput
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Distance = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float MaxDistance = 2500.0f;
	// Degrees between the view direction and the target.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Angle = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float HalfFieldOfView = 80.0f;
	// 0 dark, 1 fully lit.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Illumination = 1.0f;
	// Visible part of the target, 0 to 1.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Exposure = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float TargetSpeed = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float Acuity = 1.0f;
};

// Line-of-sight results shared by all agents for a short time.
class AUTONOMOUSAI_API FAutonSightCache
{
public:
	bool IsVisible(const UWorld& World, const FVector& From, const FVector& To, const AActor* IgnoreA, const AActor* IgnoreB);
	void Invalidate() { Entries.Reset(); }
	int32 Hits = 0;
	int32 Misses = 0;
private:
	struct FKey
	{
		FIntVector A, B;
		bool operator==(const FKey& Other) const { return A == Other.A && B == Other.B; }
		friend uint32 GetTypeHash(const FKey& Key) { return HashCombineFast(GetTypeHash(Key.A), GetTypeHash(Key.B)); }
	};
	struct FEntry { double Expires; bool bVisible; };
	TMap<FKey, FEntry> Entries;
};

namespace AutonSenses
{
	// 0 not noticed, 1 certain.
	AUTONOMOUSAI_API float EvaluateSight(const FAutonSightInput& Input);
	// Walls muffle; each reduces what is left. Returns 0 when inaudible.
	AUTONOMOUSAI_API float EvaluateHearing(float Distance, float Radius, float Loudness, int32 WallsBetween, float AmbientNoise);
	// Estimated from the movable, stationary and static lights of the level.
	AUTONOMOUSAI_API float EstimateIllumination(const UWorld& World, const FVector& Location, const AActor* Ignore);
	AUTONOMOUSAI_API float EstimateExposure(const UWorld& World, const FVector& Eye, const AActor& Target, const AActor* Ignore, FAutonSightCache& Cache);
	AUTONOMOUSAI_API int32 CountWalls(const UWorld& World, const FVector& From, const FVector& To, const AActor* Ignore);
}
