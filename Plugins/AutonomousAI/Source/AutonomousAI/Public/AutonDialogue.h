#pragma once

#include "AutonWorld.h"

// What a language model is given: only things this agent believes.
struct FAutonDialogueRequest
{
	FAutonId Agent = 0;
	FString SpeakerText;
	FString Context;
	TArray<FGameplayTag> AllowedGoals;
};

// What is left of a model's answer after validation.
struct FAutonDialogueReply
{
	FString Line;
	FGameplayTag Goal;
	float Strength = 0.0f;
};

// Implement for any local model. Answer on the game thread; an empty string means failure.
class AUTONOMOUSAI_API IAutonDialogueProvider
{
public:
	virtual ~IAutonDialogueProvider() = default;
	virtual void Generate(const FAutonDialogueRequest& Request, TFunction<void(const FString& RawJson)> OnDone) = 0;
};

// Talks to an OpenAI-compatible server on this computer. Other hosts are refused.
class AUTONOMOUSAI_API FAutonLoopbackProvider : public IAutonDialogueProvider
{
public:
	FAutonLoopbackProvider(FString InUrl, FString InModel) : Url(MoveTemp(InUrl)), Model(MoveTemp(InModel)) {}
	static bool IsLoopbackUrl(const FString& Url);
	virtual void Generate(const FAutonDialogueRequest& Request, TFunction<void(const FString& RawJson)> OnDone) override;
private:
	FString Url;
	FString Model;
};

namespace AutonDialogue
{
	AUTONOMOUSAI_API FAutonDialogueRequest MakeRequest(const FAutonWorld& World, FAutonId Agent, const FString& SpeakerText);
	// Accepts {"line": string, "goal": string, "strength": 0..1} and nothing else.
	// The goal must be on the request's list. Never calls into the engine.
	AUTONOMOUSAI_API bool Validate(const FAutonDialogueRequest& Request, const FString& RawJson, FAutonDialogueReply& Out, FString& OutError);
	// The only effect a reply can have: a bounded, expiring preference.
	AUTONOMOUSAI_API bool Apply(FAutonWorld& World, FAutonId Agent, const FAutonDialogueReply& Reply);
	// Used without a model. Deterministic, built from mood, need and goal.
	AUTONOMOUSAI_API FString MakeFallbackLine(const FAutonWorld& World, FAutonId Agent, FAutonId Listener);
}
