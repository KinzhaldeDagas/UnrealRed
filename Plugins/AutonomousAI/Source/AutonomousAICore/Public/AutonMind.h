#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "AutonMind.generated.h"

// Agents, sites and external actors share one identifier space. 0 is invalid.
using FAutonId = int64;

// How an agent came to hold a belief. Something it does not know has no belief.
UENUM(BlueprintType)
enum class EAutonSource : uint8 { Observed, Communicated, Inferred };

// One statement held by one agent. It may be wrong or out of date.
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonBelief
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Subject = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FGameplayTag Predicate;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Value = 1.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") EAutonSource Source = EAutonSource::Observed;
	// Confidence when Time was current. Use FAutonKnowledge::Confidence for now.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Confidence = 1.0f;
	// When the information was first-hand, also for something heard from others.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double Time = 0.0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Informant = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") uint8 Hops = 0;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonMemorySettings
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="8")) int32 MaxBeliefs = 96;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="4")) int32 MaxEpisodes = 48;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="4")) int32 MaxPlaces = 64;
	// Places barely move, characters do.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="1")) float SiteHalfLifeSeconds = 7.0f * 86400.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="1")) float ActorHalfLifeSeconds = 900.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI", meta=(ClampMin="1")) float EpisodeHalfLifeSeconds = 2.0f * 86400.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="AI") float ForgetBelow = 0.05f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonKnowledge
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonBelief> Beliefs;

	static bool IsPlace(FGameplayTag Predicate);
	static float Confidence(const FAutonBelief& Belief, double Now, const FAutonMemorySettings& Settings);
	// Merges by (subject, predicate). Weaker or older information does not
	// overwrite stronger information. Returns true when something changed.
	bool Learn(const FAutonBelief& New, double Now, const FAutonMemorySettings& Settings);
	const FAutonBelief* Find(FAutonId Subject, FGameplayTag Predicate) const;
	void Forget(FAutonId Subject, FGameplayTag Predicate);
	void Decay(double Now, const FAutonMemorySettings& Settings);
	// Beliefs worth telling somebody else, best first.
	void SelectNews(double Now, const FAutonMemorySettings& Settings, int32 Max, TArray<FAutonBelief>& Out) const;
	// What a listener makes of a belief, given their trust in the speaker.
	static FAutonBelief Relay(const FAutonBelief& Belief, FAutonId Speaker, float Trust, double Now, const FAutonMemorySettings& Settings);
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonEpisode
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FGameplayTag Event;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Subject = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double Time = 0.0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Importance = 0.5f;
	// -1 very bad, 1 very good.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Valence = 0.0f;
};

// What repeated episodes taught: "this subject tends to do that to me".
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonConcept
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FGameplayTag Event;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Subject = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int32 Count = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float MeanValence = 0.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonPlace
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FIntVector Cell = FIntVector::ZeroValue;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Danger = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int32 Visits = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") double Time = 0.0;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonMemory
{
	GENERATED_BODY()
	static constexpr double CellSize = 1000.0;

	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonEpisode> Episodes;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonConcept> Concepts;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") TArray<FAutonPlace> Places;

	static FIntVector ToCell(const FVector& Location);
	static float Strength(const FAutonEpisode& Episode, double Now, const FAutonMemorySettings& Settings);
	void Remember(const FAutonEpisode& Episode, const FAutonMemorySettings& Settings);
	// Strongest matching episode. An invalid tag or a zero subject matches anything.
	const FAutonEpisode* Recall(FGameplayTag Event, FAutonId Subject, double Now, const FAutonMemorySettings& Settings) const;
	const FAutonConcept* FindConcept(FGameplayTag Event, FAutonId Subject) const;
	void Visit(const FVector& Location, double Now, const FAutonMemorySettings& Settings);
	void MarkDanger(const FVector& Location, float Danger, double Now, const FAutonMemorySettings& Settings);
	float DangerAt(const FVector& Location, double Now) const;
	int32 VisitsAt(const FVector& Location) const;
	void Decay(double Now, const FAutonMemorySettings& Settings);

private:
	FAutonPlace& FindOrAddPlace(const FVector& Location, const FAutonMemorySettings& Settings);
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonRelationship
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") int64 Other = 0;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Trust = 0.0f;       // -1..1
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Affinity = 0.0f;    // -1..1
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Fear = 0.0f;        // 0..1
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Familiarity = 0.0f; // 0..1
	bool IsHostile() const { return Affinity < -0.5f; }
	void Change(float TrustDelta, float AffinityDelta, float FearDelta, float FamiliarityDelta);
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonPersonality
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Courage = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Aggression = 0.3f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Sociability = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Diligence = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Greed = 0.3f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Empathy = 0.5f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="1")) float Curiosity = 0.4f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonEmotion
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Fear = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Anger = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Stress = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Joy = 0.0f;
	void Decay(double Seconds);
	// The same event frightens a timid character and angers an aggressive one.
	void Appraise(const FAutonEpisode& Episode, const FAutonPersonality& Personality);
};

// Physical condition. A damage system writes it; planning, movement and emotion read it.
USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonBody
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Health = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Mobility = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Manipulation = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Vision = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Pain = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Bleeding = 0.0f; // Health per hour.
	bool IsAlive() const { return Health > 0.0f; }
	void Sanitize();
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonNeeds
{
	GENERATED_BODY()
	// 0 satisfied, 1 critical.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Hunger = 0.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Thirst = 0.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Fatigue = 0.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Social = 0.2f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonStack
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FGameplayTag Item;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") float Amount = 0.0f;
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonOutcome
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") FGameplayTag Action;
	// Recency-weighted counts.
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Successes = 0.0f;
	UPROPERTY(BlueprintReadOnly, SaveGame, Category="AI") float Failures = 0.0f;
	// 1 with no experience, up to 3 when it nearly always failed.
	float CostMultiplier() const { return 1.0f + 2.0f * Failures / (Failures + Successes + 2.0f); }
	void Record(bool bSuccess);
};

USTRUCT(BlueprintType)
struct AUTONOMOUSAICORE_API FAutonScheduleEntry
{
	GENERATED_BODY()
	// A fact that is 1 during these hours and 0 otherwise. Wraps past midnight.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI") FGameplayTag Fact;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="24")) float StartHour = 8.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="AI", meta=(ClampMin="0", ClampMax="24")) float EndHour = 17.0f;
	bool Covers(float Hour) const { return StartHour <= EndHour ? Hour >= StartHour && Hour < EndHour : Hour >= StartHour || Hour < EndHour; }
};
