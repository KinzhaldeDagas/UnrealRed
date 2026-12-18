#pragma once

#include "CoreMinimal.h"
#include "RedFactionAIController.h"
#include "RedFactionMultiplayerBotSkill.h"
#include "RedFactionMultiplayerBotController.generated.h"

class ARedFactionImportedLevelActor;
class ARedFactionBrowserCharacter;

// A host multiplayer opponent owns one persistent identity across RF bodies.
// It uses the selected Original/Unreal backend; host orchestration is an extension.
UCLASS()
class UNREALRED_API ARedFactionMultiplayerBotController : public ARedFactionAIController
{
    GENERATED_BODY()

public:
    ARedFactionMultiplayerBotController();
    bool InitializeLocalBot(ARedFactionImportedLevelActor* LevelActor, int32 BotNumber,
        ERedFactionMultiplayerBotSkill Skill, FString& OutError);
    bool IsLocalBotReadyForSession(int64 Revision) const;
    void RetireLocalMultiplayerRoundBodies();
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(EEndPlayReason::Type EndPlayReason) override;

private:
    bool SpawnFreshBotBody(FString& OutError);
    bool RetireCompletedBody(ARedFactionBrowserCharacter* Body);

    TWeakObjectPtr<ARedFactionImportedLevelActor> BotLevel;
    ERedFactionMultiplayerBotSkill BotSkill = ERedFactionMultiplayerBotSkill::Normal;
    int64 BoundSessionRevision = 0;
    double NextSpawnAttemptSeconds = 0.0;
    int32 FailedSpawnAttempts = 0;
    uint64 BotBodyCleanupSequence = 0;
    bool bRetiringCompletedBody = false;
    bool bRoundBodyCleanupActive = false;
    bool bEndingLocalBotPlay = false;
    bool bInitializedLocalBot = false;
    bool bAdvanceLifeOnNextRoundSpawn = false;
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> PendingDeathBodies;
    TArray<TWeakObjectPtr<ARedFactionBrowserCharacter>> RetainedCorpses;
};
